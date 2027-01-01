// Write a reproducible MODEL_DIR for the CUDA MNIST baseline. Fixed seed, no
// dataset download. Blood is by Anomaly; see LICENSE.
//
//   weights.bin  234,752 signed bytes, then 394 little-endian i32 biases
//   pixels.bin   7,840,000 signed bytes, 0 to 127
//   expect.bin   100,000 little-endian i32 scores from the same INT8 math
//   labels.bin   10,000 bytes, argmax of those scores
//
// Build: gcc -O2 gen_model.c -o gen-model
//        cl /O2 gen_model.c /Fe:gen-model.exe

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    IMAGES = 10000,
    INPUTS = 784,
    HIDDEN1 = 256,
    HIDDEN2 = 128,
    OUTPUTS = 10,
    WEIGHTS = HIDDEN1 * INPUTS + HIDDEN2 * HIDDEN1 + OUTPUTS * HIDDEN2,
    BIASES = HIDDEN1 + HIDDEN2 + OUTPUTS,
    SCORES = IMAGES * OUTPUTS
};

static const uint32_t kShifts[2] = {11, 8};

static uint32_t lcg(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return *state;
}

static void write_i32_le(uint8_t *p, int32_t v) {
    const uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
    p[3] = (uint8_t)(u >> 24);
}

static int write_file(const char *dir, const char *name, const void *data, size_t bytes) {
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        return 1;
    }
    const size_t n = fwrite(data, 1, bytes, f);
    fclose(f);
    return n == bytes ? 0 : 1;
}

static void fill(int8_t *weights, int32_t *bias, int8_t *images) {
    uint32_t state = 1;
    for (uint32_t i = 0; i < WEIGHTS; ++i) weights[i] = (int8_t)((lcg(&state) >> 16) & 0xff);
    for (uint32_t i = 0; i < BIASES; ++i) bias[i] = (int32_t)(lcg(&state) % 2001u) - 1000;
    for (uint32_t i = 0; i < IMAGES * INPUTS; ++i) images[i] = (int8_t)(lcg(&state) % 128u);
}

static void scores_for(const int8_t *weights, const int32_t *bias, const int8_t *images, int32_t *scores,
                       uint8_t *labels) {
    for (uint32_t row = 0; row < IMAGES; ++row) {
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
        uint32_t best = 0;
        for (uint32_t j = 0; j < OUTPUTS; ++j) {
            int32_t acc = b[j];
            for (uint32_t i = 0; i < HIDDEN2; ++i) acc += hidden2[i] * (int32_t)w[j * HIDDEN2 + i];
            scores[row * OUTPUTS + j] = acc;
            if (acc > scores[row * OUTPUTS + best]) best = j;
        }
        labels[row] = (uint8_t)best;
    }
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: gen-model MODEL_DIR\n");
        return 2;
    }
    int8_t *weights = (int8_t *)malloc(WEIGHTS);
    int32_t *bias = (int32_t *)malloc(BIASES * sizeof(int32_t));
    int8_t *images = (int8_t *)malloc(IMAGES * INPUTS);
    int32_t *scores = (int32_t *)malloc(SCORES * sizeof(int32_t));
    uint8_t *labels = (uint8_t *)malloc(IMAGES);
    uint8_t *raw = (uint8_t *)malloc(WEIGHTS + BIASES * 4);
    uint8_t *expect = (uint8_t *)malloc(SCORES * 4);
    if (!weights || !bias || !images || !scores || !labels || !raw || !expect) return 1;

    fill(weights, bias, images);
    scores_for(weights, bias, images, scores, labels);
    memcpy(raw, weights, WEIGHTS);
    for (uint32_t i = 0; i < BIASES; ++i) write_i32_le(raw + WEIGHTS + i * 4, bias[i]);
    for (uint32_t i = 0; i < SCORES; ++i) write_i32_le(expect + i * 4, scores[i]);

    int status = write_file(argv[1], "weights.bin", raw, WEIGHTS + BIASES * 4) ||
                 write_file(argv[1], "pixels.bin", images, IMAGES * INPUTS) ||
                 write_file(argv[1], "expect.bin", expect, SCORES * 4) ||
                 write_file(argv[1], "labels.bin", labels, IMAGES);

    free(expect);
    free(raw);
    free(labels);
    free(scores);
    free(images);
    free(bias);
    free(weights);
    return status;
}
