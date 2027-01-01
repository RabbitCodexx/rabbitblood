// CUDA C++ port of the hand-written PTX dense kernel in ../direct.c.
// External benchmark baseline only: not part of the RabbitBlood host or
// compiler build. Same INT8 math, packed layout and launch shape, so this
// file can later be built with nvcc and with Rysana's ftlc-cuda.
// Blood is by Anomaly; see LICENSE.
//
// Correspondence with the PTX in ../direct.c:
//   channel, row          mad.lo of block and thread indices
//   xrow, wcol            first word of this row / this channel
//   acc                   bias, then one dp4a.s32.s32 per packed word
//   last                  INT32 score at dst[row * cols + channel]
//   hidden                ReLU, unsigned shift, saturate at 127, packed u8
//
// Host packing and launch match prepare() and execute() in ../direct.c:
//   four signed bytes per word; word p of neuron j at w[p * neurons + j]
//   page-locked upload, one launch per layer, 32 x 16 threads per block
//   MNIST 784-256-128-10, timed batch of 1,000 images, 10,000 INT32 scores
//   verification covers all 10,000 images and 100,000 scores

#include <cuda_runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

enum {
    ROWS = 1000,
    INPUTS = 784,
    HIDDEN1 = 256,
    HIDDEN2 = 128,
    OUTPUTS = 10,
    LAYERS = 3,
    WEIGHTS = HIDDEN1 * INPUTS + HIDDEN2 * HIDDEN1 + OUTPUTS * HIDDEN2,
    BIASES = HIDDEN1 + HIDDEN2 + OUTPUTS,
    SCORES = ROWS * OUTPUTS,
    COLS_PER_BLOCK = 32,
    ROWS_PER_BLOCK = 16,
    IMAGES = 10000,
    BATCHES = IMAGES / ROWS,
    ALL_SCORES = IMAGES * OUTPUTS
};

static const uint32_t kDims[4] = {INPUTS, HIDDEN1, HIDDEN2, OUTPUTS};
static const uint32_t kShifts[2] = {11, 8};

// One thread owns one (row, channel) pair. Four signed bytes share a word.
// Word p of channel j sits at w[p * cols + j], so neighbouring threads read
// neighbouring words. Zero-padded weights cancel any padding in the input.
extern "C" __global__ void dense(const uint32_t *x, const uint32_t *w, const int32_t *bias, void *dst,
                                 uint32_t rows, uint32_t words, uint32_t cols, uint32_t shift, uint32_t last) {
    const uint32_t channel = blockIdx.x * blockDim.x + threadIdx.x;
    const uint32_t row = blockIdx.y * blockDim.y + threadIdx.y;
    if (channel >= cols || row >= rows) return;

    const uint32_t *xrow = x + row * words;
    const uint32_t *wcol = w + channel;
    int32_t acc = bias[channel];
    for (uint32_t p = 0; p < words; ++p) {
        acc = __dp4a((int)xrow[p], (int)wcol[(size_t)p * cols], acc);
    }

    if (last) {
        ((int32_t *)dst)[row * cols + channel] = acc;
        return;
    }

    uint32_t v = acc < 0 ? 0u : (uint32_t)acc;
    v >>= shift;
    if (v > 127u) v = 127u;
    const uint32_t padded = (cols + 3u) & ~3u;
    ((uint8_t *)dst)[row * padded + channel] = (uint8_t)v;
}

typedef struct {
    const uint32_t *input;
    const uint32_t *weights;
    const int32_t *bias;
    void *output;
    uint32_t words, cols, shift, last;
} Layer;

typedef struct {
    uint8_t *memory;
    uint8_t *host;
    uint64_t input_bytes;
    uint32_t stride;
    Layer layers[LAYERS];
} Plan;

typedef struct {
    double host_copy, upload, launch, download, sync, output_copy, total;
} Times;

static uint64_t aligned(uint64_t bytes) { return (bytes + 255) & ~(uint64_t)255; }

static double now_ms(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
#endif
}

static int cuda_ok(cudaError_t err, const char *what) {
    if (err == cudaSuccess) return 0;
    fprintf(stderr, "%s: %s\n", what, cudaGetErrorString(err));
    return 1;
}

static void release_plan(Plan *p) {
    if (p->memory) cudaFree(p->memory);
    if (p->host) cudaFreeHost(p->host);
    memset(p, 0, sizeof(*p));
}

static int pack_weights(uint8_t *packed, const int8_t *w, uint32_t k, uint32_t n) {
    const uint32_t words = (k + 3) / 4;
    memset(packed, 0, (size_t)words * n * 4);
    for (uint32_t col = 0; col < n; ++col) {
        for (uint32_t i = 0; i < words; ++i) {
            const uint32_t take = k - i * 4 < 4 ? k - i * 4 : 4;
            memcpy(packed + ((size_t)i * n + col) * 4, w + (size_t)col * k + (size_t)i * 4, take);
        }
    }
    return 0;
}

// Same bound as rb_nvidia_open in ../direct.c: every partial sum, including
// the bias, must fit a signed 32-bit integer.
static int bias_fits(const int32_t *bias) {
    uint32_t offset = 0;
    for (uint32_t j = 0; j < LAYERS; ++j) {
        const int32_t limit = INT32_MAX - (int32_t)kDims[j] * 16384;
        for (uint32_t i = 0; i < kDims[j + 1]; ++i) {
            const int32_t v = bias[offset++];
            if (v < -limit || v > limit) {
                fprintf(stderr, "bias %u is outside the INT32 accumulation bound\n", offset - 1);
                return 0;
            }
        }
    }
    return 1;
}

static int prepare(Plan *p, const int8_t *w, const int32_t *bias) {
    uint64_t total = 0, at[LAYERS][3];
    p->stride = (INPUTS + 3) & ~3u;
    p->input_bytes = (uint64_t)ROWS * p->stride;
    total = aligned(p->input_bytes);
    uint64_t largest = 0;
    for (uint32_t j = 0; j < LAYERS; ++j) {
        const uint64_t n = kDims[j + 1], words = (kDims[j] + 3) / 4;
        const uint64_t sizes[3] = {
            words * n * 4, n * 4, j + 1 == LAYERS ? (uint64_t)ROWS * n * 4 : (uint64_t)ROWS * ((n + 3) & ~3u)
        };
        if (sizes[0] > largest) largest = sizes[0];
        for (int i = 0; i < 3; ++i) {
            at[j][i] = total;
            total += aligned(sizes[i]);
        }
    }

    uint8_t *packed = (uint8_t *)malloc((size_t)largest);
    if (!packed) return 1;
    if (cuda_ok(cudaMalloc((void **)&p->memory, (size_t)total), "cudaMalloc") ||
        cuda_ok(cudaMallocHost((void **)&p->host, (size_t)(aligned(p->input_bytes) + (uint64_t)SCORES * 4)),
                "cudaMallocHost")) {
        free(packed);
        release_plan(p);
        return 1;
    }

    const int8_t *layer_w = w;
    const int32_t *layer_b = bias;
    int status = 0;
    for (uint32_t j = 0; !status && j < LAYERS; ++j) {
        const uint32_t k = kDims[j], n = kDims[j + 1], words = (k + 3) / 4;
        Layer *layer = &p->layers[j];
        pack_weights(packed, layer_w, k, n);
        layer->input = (const uint32_t *)(j ? p->layers[j - 1].output : p->memory);
        layer->weights = (const uint32_t *)(p->memory + at[j][0]);
        layer->bias = (const int32_t *)(p->memory + at[j][1]);
        layer->output = p->memory + at[j][2];
        layer->words = words;
        layer->cols = n;
        layer->last = j + 1 == LAYERS;
        layer->shift = layer->last ? 0 : kShifts[j];
        if (cuda_ok(cudaMemcpy((void *)layer->weights, packed, (size_t)words * n * 4, cudaMemcpyHostToDevice),
                    "upload weights") ||
            cuda_ok(cudaMemcpy((void *)layer->bias, layer_b, (size_t)n * 4, cudaMemcpyHostToDevice), "upload bias")) {
            status = 1;
        }
        layer_w += (size_t)n * k;
        layer_b += n;
    }
    free(packed);
    if (status) release_plan(p);
    return status;
}

// One timed round: host copy, upload, 3 launches, download, sync, output copy.
// CPU verification is outside this call.
static int execute(Plan *p, cudaStream_t stream, const int8_t *x, int32_t *y, Times *times) {
    uint8_t *scores = p->host + aligned(p->input_bytes);
    const double t0 = times ? now_ms() : 0;
    if (p->stride == INPUTS) memcpy(p->host, x, (size_t)p->input_bytes);
    else {
        for (uint32_t row = 0; row < ROWS; ++row) {
            memcpy(p->host + (size_t)row * p->stride, x + (size_t)row * INPUTS, INPUTS);
        }
    }
    const double t1 = times ? now_ms() : 0;
    int failed = cuda_ok(cudaMemcpyAsync(p->memory, p->host, (size_t)p->input_bytes, cudaMemcpyHostToDevice, stream),
                         "upload input");
    if (!failed) failed = cuda_ok(cudaStreamSynchronize(stream), "upload sync");
    const double t2 = times ? now_ms() : 0;
    for (uint32_t j = 0; !failed && j < LAYERS; ++j) {
        Layer *l = &p->layers[j];
        const uint32_t width = l->cols < COLS_PER_BLOCK ? l->cols : COLS_PER_BLOCK;
        dense<<<dim3((l->cols + width - 1) / width, (ROWS + ROWS_PER_BLOCK - 1) / ROWS_PER_BLOCK),
                dim3(width, ROWS_PER_BLOCK), 0, stream>>>(
            l->input, l->weights, l->bias, l->output, ROWS, l->words, l->cols, l->shift, l->last);
        failed = cuda_ok(cudaGetLastError(), "launch dense");
    }
    if (!failed) failed = cuda_ok(cudaStreamSynchronize(stream), "launch sync");
    const double t3 = times ? now_ms() : 0;
    if (!failed) {
        failed = cuda_ok(cudaMemcpyAsync(scores, p->layers[LAYERS - 1].output, (size_t)SCORES * 4,
                                         cudaMemcpyDeviceToHost, stream),
                         "download scores");
    }
    const double t4 = times ? now_ms() : 0;
    if (cuda_ok(cudaStreamSynchronize(stream), "synchronize") || failed) return 1;
    const double t5 = times ? now_ms() : 0;
    memcpy(y, scores, (size_t)SCORES * 4);
    const double t6 = times ? now_ms() : 0;
    if (times) {
        times->host_copy = t1 - t0;
        times->upload = t2 - t1;
        times->launch = t3 - t2;
        times->download = t4 - t3;
        times->sync = t5 - t4;
        times->output_copy = t6 - t5;
        times->total = t6 - t0;
    }
    return 0;
}

static int32_t dp4a_s32(uint32_t a, uint32_t b, int32_t acc) {
    for (int i = 0; i < 4; ++i) {
        const int32_t xa = (int8_t)((a >> (8 * i)) & 0xff);
        const int32_t xb = (int8_t)((b >> (8 * i)) & 0xff);
        acc += xa * xb;
    }
    return acc;
}

static uint32_t load_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static void cpu_dense(const uint8_t *x, const uint8_t *w, const int32_t *bias, void *dst, uint32_t rows,
                      uint32_t words, uint32_t cols, uint32_t shift, uint32_t last) {
    const uint32_t padded = (cols + 3u) & ~3u;
    for (uint32_t row = 0; row < rows; ++row) {
        for (uint32_t channel = 0; channel < cols; ++channel) {
            int32_t acc = bias[channel];
            for (uint32_t p = 0; p < words; ++p) {
                const uint32_t xv = load_u32(x + ((size_t)row * words + p) * 4);
                const uint32_t wv = load_u32(w + ((size_t)p * cols + channel) * 4);
                acc = dp4a_s32(xv, wv, acc);
            }
            if (last) {
                ((int32_t *)dst)[row * cols + channel] = acc;
            } else {
                uint32_t v = acc < 0 ? 0u : (uint32_t)acc;
                v >>= shift;
                if (v > 127u) v = 127u;
                ((uint8_t *)dst)[row * padded + channel] = (uint8_t)v;
            }
        }
    }
}

static void cpu_batch(const int8_t *weights, const int32_t *bias, const int8_t *images, int32_t *scores) {
    const uint32_t stride = (INPUTS + 3) & ~3u;
    uint8_t *x = (uint8_t *)calloc(ROWS, stride);
    uint8_t *h1 = (uint8_t *)calloc(ROWS, (HIDDEN1 + 3) & ~3u);
    uint8_t *h2 = (uint8_t *)calloc(ROWS, (HIDDEN2 + 3) & ~3u);
    uint8_t *packed = (uint8_t *)malloc((size_t)((INPUTS + 3) / 4) * HIDDEN1 * 4);
    const int8_t *w = weights;
    const int32_t *b = bias;
    for (uint32_t row = 0; row < ROWS; ++row) memcpy(x + (size_t)row * stride, images + (size_t)row * INPUTS, INPUTS);

    pack_weights(packed, w, INPUTS, HIDDEN1);
    cpu_dense(x, packed, b, h1, ROWS, (INPUTS + 3) / 4, HIDDEN1, kShifts[0], 0);
    w += (size_t)HIDDEN1 * INPUTS;
    b += HIDDEN1;

    packed = (uint8_t *)realloc(packed, (size_t)((HIDDEN1 + 3) / 4) * HIDDEN2 * 4);
    pack_weights(packed, w, HIDDEN1, HIDDEN2);
    cpu_dense(h1, packed, b, h2, ROWS, (HIDDEN1 + 3) / 4, HIDDEN2, kShifts[1], 0);
    w += (size_t)HIDDEN2 * HIDDEN1;
    b += HIDDEN2;

    packed = (uint8_t *)realloc(packed, (size_t)((HIDDEN2 + 3) / 4) * OUTPUTS * 4);
    pack_weights(packed, w, HIDDEN2, OUTPUTS);
    cpu_dense(h2, packed, b, scores, ROWS, (HIDDEN2 + 3) / 4, OUTPUTS, 0, 1);

    free(packed);
    free(h2);
    free(h1);
    free(x);
}

static void scalar_batch(const int8_t *weights, const int32_t *bias, const int8_t *images, int32_t *scores) {
    for (uint32_t row = 0; row < ROWS; ++row) {
        int32_t hidden1[HIDDEN1], hidden2[HIDDEN2];
        const int8_t *x = images + (size_t)row * INPUTS;
        const int8_t *w = weights;
        const int32_t *b = bias;
        for (uint32_t j = 0; j < HIDDEN1; ++j) {
            int32_t acc = b[j];
            for (uint32_t i = 0; i < INPUTS; ++i) acc += (int32_t)x[i] * (int32_t)w[j * INPUTS + i];
            uint32_t v = acc < 0 ? 0u : (uint32_t)acc;
            v >>= kShifts[0];
            hidden1[j] = v > 127u ? 127 : (int32_t)v;
        }
        w += (size_t)HIDDEN1 * INPUTS;
        b += HIDDEN1;
        for (uint32_t j = 0; j < HIDDEN2; ++j) {
            int32_t acc = b[j];
            for (uint32_t i = 0; i < HIDDEN1; ++i) acc += hidden1[i] * (int32_t)w[j * HIDDEN1 + i];
            uint32_t v = acc < 0 ? 0u : (uint32_t)acc;
            v >>= kShifts[1];
            hidden2[j] = v > 127u ? 127 : (int32_t)v;
        }
        w += (size_t)HIDDEN2 * HIDDEN1;
        b += HIDDEN2;
        for (uint32_t j = 0; j < OUTPUTS; ++j) {
            int32_t acc = b[j];
            for (uint32_t i = 0; i < HIDDEN2; ++i) acc += hidden2[i] * (int32_t)w[j * HIDDEN2 + i];
            scores[row * OUTPUTS + j] = acc;
        }
    }
}

static void cpu_all(const int8_t *weights, const int32_t *bias, const int8_t *images, int32_t *cpu, int32_t *scalar) {
    for (uint32_t batch = 0; batch < BATCHES; ++batch) {
        cpu_batch(weights, bias, images + (size_t)batch * ROWS * INPUTS, cpu + (size_t)batch * SCORES);
        scalar_batch(weights, bias, images + (size_t)batch * ROWS * INPUTS, scalar + (size_t)batch * SCORES);
    }
}

static int read_file(const char *path, void *dst, size_t bytes) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        return 1;
    }
    const size_t n = fread(dst, 1, bytes, f);
    fclose(f);
    if (n != bytes) {
        fprintf(stderr, "%s: expected %zu bytes\n", path, bytes);
        return 1;
    }
    return 0;
}

static int write_scores(const char *path, const int32_t *scores) {
    uint8_t *raw = (uint8_t *)malloc(ALL_SCORES * 4);
    if (!raw) return 1;
    for (uint32_t i = 0; i < ALL_SCORES; ++i) {
        const uint32_t u = (uint32_t)scores[i];
        raw[i * 4] = (uint8_t)u;
        raw[i * 4 + 1] = (uint8_t)(u >> 8);
        raw[i * 4 + 2] = (uint8_t)(u >> 16);
        raw[i * 4 + 3] = (uint8_t)(u >> 24);
    }
    FILE *f = fopen(path, "wb");
    int status = !f || fwrite(raw, 1, ALL_SCORES * 4, f) != ALL_SCORES * 4;
    if (f) fclose(f);
    free(raw);
    if (status) fprintf(stderr, "cannot write %s\n", path);
    return status;
}

static int32_t read_i32_le(const uint8_t *p) {
    const uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int32_t)v;
}

static uint32_t lcg(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return *state;
}

static void fill_synthetic(int8_t *weights, int32_t *bias, int8_t *images) {
    uint32_t state = 1;
    for (uint32_t i = 0; i < WEIGHTS; ++i) weights[i] = (int8_t)((lcg(&state) >> 16) & 0xff);
    for (uint32_t i = 0; i < BIASES; ++i) bias[i] = (int32_t)(lcg(&state) % 2001u) - 1000;
    for (uint32_t i = 0; i < IMAGES * INPUTS; ++i) images[i] = (int8_t)(lcg(&state) % 128u);
}

static int load_model(const char *dir, int8_t *weights, int32_t *bias, int8_t *images, int32_t *expect,
                      uint8_t *labels) {
    char path[4096];
    uint8_t *raw = (uint8_t *)malloc(WEIGHTS + BIASES * 4);
    uint8_t *want = (uint8_t *)malloc(ALL_SCORES * 4);
    if (!raw || !want) {
        free(want);
        free(raw);
        return 1;
    }
    snprintf(path, sizeof(path), "%s/weights.bin", dir);
    int status = read_file(path, raw, WEIGHTS + BIASES * 4);
    snprintf(path, sizeof(path), "%s/pixels.bin", dir);
    if (!status) status = read_file(path, images, IMAGES * INPUTS);
    snprintf(path, sizeof(path), "%s/expect.bin", dir);
    if (!status) status = read_file(path, want, ALL_SCORES * 4);
    snprintf(path, sizeof(path), "%s/labels.bin", dir);
    if (!status) status = read_file(path, labels, IMAGES);
    if (!status) {
        for (uint32_t i = 0; i < WEIGHTS; ++i) weights[i] = (int8_t)raw[i];
        for (uint32_t i = 0; i < BIASES; ++i) bias[i] = read_i32_le(raw + WEIGHTS + i * 4);
        for (uint32_t i = 0; i < ALL_SCORES; ++i) expect[i] = read_i32_le(want + i * 4);
    }
    free(want);
    free(raw);
    return status;
}

static uint32_t count_mismatch(const int32_t *got, const int32_t *want, uint32_t n) {
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (got[i] != want[i]) ++wrong;
    }
    return wrong;
}

static void print_times(uint32_t round, const Times *t) {
    printf("round %u host_copy_ms=%.6f upload_ms=%.6f launch_ms=%.6f download_ms=%.6f sync_ms=%.6f "
           "output_copy_ms=%.6f total_ms=%.6f\n",
           round, t->host_copy, t->upload, t->launch, t->download, t->sync, t->output_copy, t->total);
}

int main(int argc, char **argv) {
    const char *model_dir = NULL;
    const char *dump_path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--dump") && i + 1 < argc) dump_path = argv[++i];
        else if (!model_dir && argv[i][0] != '-') model_dir = argv[i];
        else {
            fprintf(stderr, "usage: mnist-cuda [MODEL_DIR] [--dump SCORES_OUT]\n");
            return 2;
        }
    }

    int8_t *weights = (int8_t *)malloc(WEIGHTS);
    int32_t *bias = (int32_t *)malloc(BIASES * sizeof(int32_t));
    int8_t *images = (int8_t *)malloc(IMAGES * INPUTS);
    int32_t *cpu = (int32_t *)malloc(ALL_SCORES * sizeof(int32_t));
    int32_t *scalar = (int32_t *)malloc(ALL_SCORES * sizeof(int32_t));
    int32_t *gpu = (int32_t *)malloc(ALL_SCORES * sizeof(int32_t));
    int32_t *expect = model_dir ? (int32_t *)malloc(ALL_SCORES * sizeof(int32_t)) : NULL;
    uint8_t *labels = model_dir ? (uint8_t *)malloc(IMAGES) : NULL;
    if (!weights || !bias || !images || !cpu || !scalar || !gpu || (model_dir && (!expect || !labels))) return 1;

    int status = 0;
    if (model_dir) status = load_model(model_dir, weights, bias, images, expect, labels);
    else fill_synthetic(weights, bias, images);
    if (!status && labels) {
        for (uint32_t i = 0; i < IMAGES; ++i) {
            if (labels[i] > 9) {
                fprintf(stderr, "labels.bin value %u is not a digit\n", i);
                status = 2;
                break;
            }
        }
    }

    if (!status && !bias_fits(bias)) status = 4;

    if (!status) {
        cpu_all(weights, bias, images, cpu, scalar);
        const uint32_t pack_wrong = count_mismatch(cpu, scalar, ALL_SCORES);
        if (pack_wrong) {
            fprintf(stderr, "packed CPU scores differ from the scalar reference: %u of %u\n", pack_wrong, ALL_SCORES);
            status = 5;
        }
        if (!status && expect) {
            const uint32_t expect_wrong = count_mismatch(cpu, expect, ALL_SCORES);
            if (expect_wrong) {
                fprintf(stderr, "CPU scores differ from expect.bin: %u of %u\n", expect_wrong, ALL_SCORES);
                status = 6;
            }
        }
    }

    int devices = 0;
    if (!status && (cudaGetDeviceCount(&devices) != cudaSuccess || devices < 1)) {
        fprintf(stderr, "no CUDA device; GPU kernel was not run\n");
        status = 3;
    }

    if (!status) {
        Plan plan;
        memset(&plan, 0, sizeof(plan));
        cudaStream_t stream = NULL;
        status = prepare(&plan, weights, bias) || cuda_ok(cudaStreamCreate(&stream), "stream");
        Times times;
        if (!status) status = execute(&plan, stream, images, gpu, NULL);  // round 0: warm-up
        for (uint32_t batch = 0; !status && batch < BATCHES; ++batch) {
            status = execute(&plan, stream, images + (size_t)batch * ROWS * INPUTS, gpu + (size_t)batch * SCORES,
                             &times);
            if (!status) print_times(batch + 1, &times);
        }
        if (stream) cudaStreamDestroy(stream);
        release_plan(&plan);
        if (!status) {
            const uint32_t wrong = count_mismatch(gpu, cpu, ALL_SCORES);
            if (wrong) {
                fprintf(stderr, "GPU scores differ from the CPU reference: %u of %u\n", wrong, ALL_SCORES);
                status = 7;
            } else if (expect && count_mismatch(gpu, expect, ALL_SCORES)) {
                fprintf(stderr, "GPU scores differ from expect.bin\n");
                status = 8;
            } else {
                printf("GPU scores match the CPU reference for %u values.\n", ALL_SCORES);
            }
        }
        if (!status && dump_path) status = write_scores(dump_path, gpu);
    }

    free(labels);
    free(expect);
    free(gpu);
    free(scalar);
    free(cpu);
    free(images);
    free(bias);
    free(weights);
    return status;
}
