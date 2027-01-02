// Signed INT8 dense graphs through NVIDIA's driver library, nvcuda.dll.
// The graphics driver installs that library. It is found at run time, so the
// build needs no NVIDIA header, import library or toolkit file.
#ifndef RB_NVIDIA_STANDALONE
#include <stdint.h>
#endif
#ifdef _WIN32
#ifndef RB_NVIDIA_STANDALONE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <stdlib.h>
#endif

#ifndef RB_NVIDIA_LIBRARY
#define RB_NVIDIA_LIBRARY L"nvcuda.dll"
#endif

// Hand-written PTX. The driver compiles it for the installed card. dp4a needs
// PTX ISA 5.0 and sm_61, so the card needs compute capability 6.1 or later.
//   https://docs.nvidia.com/cuda/parallel-thread-execution/
// One thread owns one (row, channel) pair. Four signed bytes share a word.
// Word p of channel j sits at w[p * cols + j], so neighbouring threads read
// neighbouring words. Zero-padded weights cancel any padding in the input.
static const char kernel[] =
    ".version 5.0\n"
    ".target sm_61\n"
    ".address_size 64\n"
    ".visible .entry dense(.param .u64 x, .param .u64 w, .param .u64 bias, .param .u64 dst,\n"
    "    .param .u32 rows, .param .u32 words, .param .u32 cols, .param .u32 shift, .param .u32 last)\n"
    "{\n"
    "    .reg .pred %p<4>;\n"
    "    .reg .b32 %r<20>;\n"
    "    .reg .b64 %a<12>;\n"
    "    mov.u32 %r0, %ctaid.x;\n"
    "    mov.u32 %r1, %ntid.x;\n"
    "    mov.u32 %r2, %tid.x;\n"
    "    mad.lo.u32 %r3, %r0, %r1, %r2;\n"      // channel
    "    mov.u32 %r0, %ctaid.y;\n"
    "    mov.u32 %r1, %ntid.y;\n"
    "    mov.u32 %r2, %tid.y;\n"
    "    mad.lo.u32 %r4, %r0, %r1, %r2;\n"      // row
    "    ld.param.u32 %r5, [rows];\n"
    "    ld.param.u32 %r6, [cols];\n"
    "    setp.ge.u32 %p0, %r3, %r6;\n"
    "    setp.ge.u32 %p1, %r4, %r5;\n"
    "    or.pred %p0, %p0, %p1;\n"
    "    @%p0 bra DONE;\n"
    "    ld.param.u32 %r7, [words];\n"
    "    ld.param.u64 %a0, [x];\n"
    "    cvta.to.global.u64 %a0, %a0;\n"
    "    mul.lo.u32 %r8, %r4, %r7;\n"
    "    mul.wide.u32 %a1, %r8, 4;\n"
    "    add.u64 %a0, %a0, %a1;\n"              // first word of this row
    "    ld.param.u64 %a2, [w];\n"
    "    cvta.to.global.u64 %a2, %a2;\n"
    "    mul.wide.u32 %a3, %r3, 4;\n"
    "    add.u64 %a2, %a2, %a3;\n"              // first word of this channel
    "    mul.wide.u32 %a4, %r6, 4;\n"
    "    ld.param.u64 %a5, [bias];\n"
    "    cvta.to.global.u64 %a5, %a5;\n"
    "    add.u64 %a5, %a5, %a3;\n"
    "    ld.global.s32 %r9, [%a5];\n"
    "LOOP:\n"
    "    ld.global.u32 %r10, [%a0];\n"
    "    ld.global.u32 %r11, [%a2];\n"
    "    dp4a.s32.s32 %r9, %r10, %r11, %r9;\n"
    "    add.u64 %a0, %a0, 4;\n"
    "    add.u64 %a2, %a2, %a4;\n"
    "    sub.u32 %r7, %r7, 1;\n"
    "    setp.ne.u32 %p2, %r7, 0;\n"
    "    @%p2 bra LOOP;\n"
    "    ld.param.u64 %a6, [dst];\n"
    "    cvta.to.global.u64 %a6, %a6;\n"
    "    ld.param.u32 %r12, [last];\n"
    "    setp.eq.u32 %p3, %r12, 0;\n"
    "    @%p3 bra.uni HIDDEN;\n"
    "    mad.lo.u32 %r13, %r4, %r6, %r3;\n"
    "    mul.wide.u32 %a7, %r13, 4;\n"
    "    add.u64 %a7, %a6, %a7;\n"
    "    st.global.s32 [%a7], %r9;\n"
    "    bra.uni DONE;\n"
    "HIDDEN:\n"                                 // ReLU, shift, saturate at 127
    "    ld.param.u32 %r14, [shift];\n"
    "    max.s32 %r9, %r9, 0;\n"
    "    shr.u32 %r9, %r9, %r14;\n"
    "    min.u32 %r9, %r9, 127;\n"
    "    add.u32 %r15, %r6, 3;\n"
    "    and.b32 %r15, %r15, 0xfffffffc;\n"
    "    mul.wide.u32 %a8, %r4, %r15;\n"
    "    cvt.u64.u32 %a9, %r3;\n"
    "    add.u64 %a8, %a8, %a9;\n"
    "    add.u64 %a8, %a6, %a8;\n"
    "    st.global.u8 [%a8], %r9;\n"
    "DONE:\n"
    "    ret;\n"
    "}\n";

// Driver entry points, resolved by name. Every call returns 0 on success.
// The _v2 names are the current 64-bit forms behind the unsuffixed API.
//   https://docs.nvidia.com/cuda/cuda-driver-api/
#define DRIVER_CALLS(X) \
    X(init, "cuInit", (unsigned)) \
    X(device_get, "cuDeviceGet", (int *, int)) \
    X(attribute, "cuDeviceGetAttribute", (int *, int, int)) \
    X(retain, "cuDevicePrimaryCtxRetain", (void **, int)) \
    X(release, "cuDevicePrimaryCtxRelease_v2", (int)) \
    X(push, "cuCtxPushCurrent", (void *)) \
    X(pop, "cuCtxPopCurrent", (void **)) \
    X(load, "cuModuleLoadData", (void **, const void *)) \
    X(unload, "cuModuleUnload", (void *)) \
    X(function, "cuModuleGetFunction", (void **, void *, const char *)) \
    X(alloc, "cuMemAlloc_v2", (uint64_t *, size_t)) \
    X(free, "cuMemFree_v2", (uint64_t)) \
    X(alloc_host, "cuMemAllocHost_v2", (void **, size_t)) \
    X(free_host, "cuMemFreeHost", (void *)) \
    X(upload, "cuMemcpyHtoD_v2", (uint64_t, const void *, size_t)) \
    X(upload_async, "cuMemcpyHtoDAsync_v2", (uint64_t, const void *, size_t, void *)) \
    X(download_async, "cuMemcpyDtoHAsync_v2", (void *, uint64_t, size_t, void *)) \
    X(stream, "cuStreamCreate", (void **, unsigned)) \
    X(stream_free, "cuStreamDestroy_v2", (void *)) \
    X(wait, "cuStreamSynchronize", (void *)) \
    X(launch, "cuLaunchKernel", (void *, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, \
                                 unsigned, void *, void **, void **))

static struct {
#define FIELD(name, symbol, args) int (WINAPI *name) args;
    DRIVER_CALLS(FIELD)
#undef FIELD
} cu;

enum { COMPUTE_MAJOR = 75, COMPUTE_MINOR = 76 };  // CUdevice_attribute
enum { COLS_PER_BLOCK = 32, ROWS_PER_BLOCK = 16 };

typedef struct {
    uint64_t input, weights, bias, output;
    uint32_t words, cols, shift, last;
#ifdef RB_NVIDIA_STANDALONE
    int tensor;
#endif
} Layer;

typedef struct {
    uint64_t id, memory;
    uint8_t *host;           // page-locked: the packed input, then the scores
    uint64_t input_bytes;    // m rows of k bytes, each row padded to a word
    uint32_t m, k, n, stride, depth;
    Layer layers[8];
} Plan;

// One device and one compiled kernel. The gate covers all state below and
// every driver call, so plans may be used from any thread, one at a time.
#define PLAN_COUNT 16
static SRWLOCK gate = SRWLOCK_INIT;
static Plan plans[PLAN_COUNT];
static uint64_t sequence;
static unsigned live;
static int ready_table, device, trim_when_idle;
static void *context, *module, *dense, *queue;
enum { COLD, QUEUED, READY, FAILED_PROBE };
static int probe_state;
#ifdef RB_NVIDIA_STANDALONE
static int compute, tried_tensor, prelinked;
static void *tensor_module, *tensor_fn;

#ifdef RB_CUDA_LOCAL
static int load_local(void) {
    uint32_t header[4];
    void *loaded = NULL, *dp = NULL, *mma = NULL;
    if (sizeof(local_image) < sizeof(header) + 64) return 0;
    memcpy(header, local_image, sizeof(header));
    if (header[0] != 0x31434252u || header[1] != (uint32_t)compute ||
        header[2] != sizeof(local_image) - sizeof(header) || header[3]) return 0;
    if (cu.load(&loaded, local_image + sizeof(header))) return 0;
    if (cu.function(&dp, loaded, "dense_tiled") ||
        (compute >= 80 && cu.function(&mma, loaded, "dense_mma128"))) {
        cu.unload(loaded);
        return 0;
    }
    // Both functions belong to the same module. Unload it exactly once.
    module = loaded;
    dense = dp;
    tensor_fn = mma;
    tried_tensor = prelinked = 1;
    return 1;
}
#endif

// Called under gate with the primary context current. Older cards and
// drivers that reject the generated PTX retain the signed dp4a kernel.
static void load_tensor(void) {
    if (compute < 80 || tried_tensor) return;
    tried_tensor = 1;
    void *loaded = NULL, *fn = NULL;
    if (cu.load(&loaded, compute >= 89 ? sm89 : sm80)) return;
    if (cu.function(&fn, loaded, "dense_mma128")) { cu.unload(loaded); return; }
    tensor_module = loaded;
    tensor_fn = fn;
}
#endif

static void shut_device(void) {
    void *old;
    if (context && !cu.push(context)) {
        if (queue) cu.stream_free(queue);
#ifdef RB_NVIDIA_STANDALONE
        if (tensor_module) cu.unload(tensor_module);
#endif
        if (module) cu.unload(module);
        cu.pop(&old);
    }
    if (context) cu.release(device);
    context = module = dense = queue = NULL;
#ifdef RB_NVIDIA_STANDALONE
    tensor_module = tensor_fn = NULL;
    tried_tensor = prelinked = 0;
#endif
    probe_state = COLD;
    trim_when_idle = 0;
}

// 0 ready, 3 no usable NVIDIA device, 4 kernel rejected, 5 resource failure.
static int open_device(void) {
    int major = 0, minor = 0, status = 5;
    void *old;
    if (context) return 0;
    if (!ready_table) {
        // Only the copy the driver put in System32. Never search PATH.
        HMODULE library = LoadLibraryExW(RB_NVIDIA_LIBRARY, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        FARPROC found;
        if (!library) return 3;
#define RESOLVE(name, symbol, args) \
        found = GetProcAddress(library, symbol); \
        if (!found) { FreeLibrary(library); return 3; } \
        memcpy(&cu.name, &found, sizeof(found));
        DRIVER_CALLS(RESOLVE)
#undef RESOLVE
        ready_table = 1;
    }
    if (cu.init(0) || cu.device_get(&device, 0) ||
        cu.attribute(&major, COMPUTE_MAJOR, device) || cu.attribute(&minor, COMPUTE_MINOR, device) ||
        major * 10 + minor < 61) return 3;
#ifdef RB_NVIDIA_STANDALONE
    compute = major * 10 + minor;
#endif
    // The primary context is shared with any other CUDA user in the process.
    // Leave its scheduling flags to the application.
    if (cu.retain(&context, device)) { context = NULL; return 5; }
    if (!cu.push(context)) {
        int loaded = 0;
#if defined(RB_NVIDIA_STANDALONE) && defined(RB_CUDA_LOCAL)
        loaded = load_local();
#endif
        if (!loaded) loaded = !cu.load(&module, kernel) && !cu.function(&dense, module, "dense");
        status = !loaded ? 4 : (cu.stream(&queue, 0) ? 5 : 0);
        cu.pop(&old);
    }
    if (status) { int state = probe_state; shut_device(); probe_state = state; }
    return status;
}

// Call with the context current.
static void release_plan(Plan *p) {
    if (p->memory) cu.free(p->memory);
    if (p->host) cu.free_host(p->host);
    memset(p, 0, sizeof(*p));
}

static uint64_t aligned(uint64_t bytes) { return (bytes + 255) & ~(uint64_t)255; }

// The caller validated every size. Bound: 2^24 weights and 2^24 cells per layer.
static int prepare(Plan *p, uint32_t m, const uint32_t *dims, uint32_t depth, const uint32_t *shifts,
                   const int8_t *w, const int32_t *bias, int allow_tensor) {
#ifndef RB_NVIDIA_STANDALONE
    (void)allow_tensor;
#endif
    uint64_t total = 0, at[8][2], largest = 0;
    p->m = m;
    p->k = dims[0];
    p->n = dims[depth];
    p->depth = depth;
    p->stride = (dims[0] + 3) & ~3u;
    p->input_bytes = (uint64_t)m * p->stride;
    // Kernels run in order on one stream. Layer j reads slot j % 2
    // and writes the opposite slot, so input and output never overlap.
    // Slot zero also holds the initial upload. Scores need four bytes.
    uint64_t slots[2] = {aligned(p->input_bytes), 0};
    for (uint32_t j = 0; j < depth; ++j) {
        const uint64_t n = dims[j+1];
        const uint64_t bytes = aligned(j + 1 == depth ? m * n * 4 : m * ((n + 3) & ~(uint64_t)3));
        const unsigned dst = (j + 1) % 2;
        if (bytes > slots[dst]) slots[dst] = bytes;
    }
    total = slots[0] + slots[1];
    for (uint32_t j = 0; j < depth; ++j) {
        const uint64_t n = dims[j+1], bytes = ((dims[j] + 3) / 4) * n * 4;
        if (bytes > largest) largest = bytes;
        at[j][0] = total;
        total += aligned(bytes);
        at[j][1] = total;
        total += aligned(n * 4);
    }
    uint8_t *packed = (uint8_t *)malloc(largest);
    int status = !packed || cu.alloc(&p->memory, total) ||
        cu.alloc_host((void **)&p->host, aligned(p->input_bytes) + (uint64_t)m * p->n * 4) ? 5 : 0;
    for (uint32_t j = 0; !status && j < depth; ++j) {
        const uint32_t k = dims[j], n = dims[j+1], words = (k + 3) / 4;
        Layer *layer = &p->layers[j];
        memset(packed, 0, (size_t)words * n * 4);
        for (uint32_t col = 0; col < n; ++col)
            for (uint32_t i = 0; i < words; ++i)
                memcpy(packed + ((size_t)i * n + col) * 4, w + (size_t)col * k + (size_t)i * 4,
                       k - i * 4 < 4 ? k - i * 4 : 4);
        layer->input = j ? p->layers[j-1].output : p->memory;
        layer->weights = p->memory + at[j][0];
        layer->bias = p->memory + at[j][1];
        layer->output = p->memory + (j % 2 ? 0 : slots[0]);
        layer->words = words;
        layer->cols = n;
        layer->last = j + 1 == depth;
        layer->shift = layer->last ? 0 : shifts[j];
#ifdef RB_NVIDIA_STANDALONE
        if (allow_tensor && m >= 32 && n >= 32 && (uint64_t)m * n * k >= (1u << 24)) {
            load_tensor();
            layer->tensor = tensor_fn != NULL;
        }
#endif
        if (cu.upload(layer->weights, packed, (size_t)words * n * 4) ||
            cu.upload(layer->bias, bias, (size_t)n * 4)) status = 5;
        w += (size_t)n * k;
        bias += n;
    }
    free(packed);
    if (status) release_plan(p);
    return status;
}

// Call with the context current. Scores reach the caller only on success.
static int execute(Plan *p, const int8_t *x, int32_t *y) {
    uint8_t *scores = p->host + aligned(p->input_bytes);
    const size_t bytes = (size_t)p->m * p->n * 4;
    if (p->stride == p->k) memcpy(p->host, x, p->input_bytes);
    else for (uint32_t row = 0; row < p->m; ++row) {
        uint8_t *dst = p->host + (size_t)row * p->stride;
        memcpy(dst, x + (size_t)row * p->k, p->k);
        memset(dst + p->k, 0, p->stride - p->k);
    }
    int failed = cu.upload_async(p->memory, p->host, p->input_bytes, queue);
    for (uint32_t j = 0; !failed && j < p->depth; ++j) {
        Layer *l = &p->layers[j];
        void *args[] = {&l->input, &l->weights, &l->bias, &l->output, &p->m,
                        &l->words, &l->cols, &l->shift, &l->last};
#ifdef RB_NVIDIA_STANDALONE
        if (l->tensor) {
            failed = cu.launch(tensor_fn, (l->cols + 63) / 64, (p->m + 127) / 128, 1,
                               256, 1, 1, 0, queue, args, NULL);
            continue;
        }
        if (prelinked) {
            failed = cu.launch(dense, (l->cols + 31) / 32, (p->m + 31) / 32, 1,
                               32, 8, 1, 0, queue, args, NULL);
            continue;
        }
#endif
        const uint32_t width = l->cols < COLS_PER_BLOCK ? l->cols : COLS_PER_BLOCK;
        failed = cu.launch(dense, (l->cols + width - 1) / width, (p->m + ROWS_PER_BLOCK - 1) / ROWS_PER_BLOCK, 1,
                           width, ROWS_PER_BLOCK, 1, 0, queue, args, NULL);
    }
    if (!failed) failed = cu.download_async(scores, p->layers[p->depth-1].output, bytes, queue);
    // Always wait: a queued command may still read or write the host buffer.
    if (cu.wait(queue) || failed) return 6;
    memcpy(y, scores, bytes);
    return 0;
}

// The worker computes a private one-element network, never application data.
// It compiles the kernel and runs both the hidden and the final branch.
static DWORD WINAPI prime_device(void *owner) {
    AcquireSRWLockExclusive(&gate);
    if (probe_state == QUEUED) {
        const uint32_t dims[] = {1, 1, 1}, shift = 0;
        const int8_t x = -7, w[] = {-7, -7};
        const int32_t bias[] = {1, -1};
        int32_t y = 0;
        void *old;
        Plan p = {0};
        int status = open_device();
        if (!status && !cu.push(context)) {
            status = prepare(&p, 1, dims, 2, &shift, w, bias, 0);
            if (!status) status = execute(&p, &x, &y);
#ifdef RB_NVIDIA_STANDALONE
            if (!status) load_tensor();
#endif
            release_plan(&p);
            cu.pop(&old);
        }
        probe_state = (!status && y == -351) ? READY : FAILED_PROBE;
    }
    ReleaseSRWLockExclusive(&gate);
    if (owner) FreeLibraryAndExitThread((HMODULE)owner, 0);
    return 0;
}

static int valid(uint32_t m, uint32_t n, uint32_t k) {
    return m && n && k && m <= 65535u * 16 && n <= 65535u * 16 &&
        (uint64_t)m*k <= 16777216 && (uint64_t)k*n <= 16777216 &&
        (uint64_t)m*n <= 16777216 && (uint64_t)m*n <= 536870912u/k;
}
#endif

// 0 ready, 7 pending, other codes mean the caller uses another path.
// Pins a hosting DLL while the worker can execute its code.
int32_t rb_nvidia_prime(void) {
#ifdef _WIN32
    if (!TryAcquireSRWLockExclusive(&gate)) return 7;
    if (probe_state == COLD) {
        HMODULE owner = NULL;
        HANDLE worker = NULL;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&prime_device, &owner)) {
            if (owner == GetModuleHandleW(NULL)) owner = NULL;
            probe_state = QUEUED;
            worker = CreateThread(NULL, 0, prime_device, owner, 0, NULL);
        }
        if (worker) CloseHandle(worker);
        else {
            if (owner) FreeLibrary(owner);
            probe_state = FAILED_PROBE;
        }
    }
    int status = probe_state == READY ? 0 : (probe_state == QUEUED ? 7 : 3);
    ReleaseSRWLockExclusive(&gate);
    return status;
#else
    return 3;
#endif
}

// 1 shape, 2 limit, 3 unavailable, 4 kernel, 5 resource.
#ifdef RB_NVIDIA_STANDALONE
int32_t rb_cuda_open(uint32_t m, const uint32_t *dims, uint64_t nd, const uint32_t *shifts, uint64_t ns,
                     const int8_t *w, uint64_t nw, const int32_t *bias, uint64_t nb, uint32_t allow_tensor, uint64_t *id) {
#else
int32_t rb_nvidia_open(uint32_t m, const uint32_t *dims, uint64_t nd, const uint32_t *shifts, uint64_t ns,
                       const int8_t *w, uint64_t nw, const int32_t *bias, uint64_t nb, uint64_t *id) {
#ifdef _WIN32
    const int allow_tensor = 0;
#endif
#endif
#ifdef _WIN32
    uint64_t weights = 0, channels = 0, offset = 0;
    if (!dims || !w || !bias || !id || nd < 2 || nd > 9 || ns != nd - 2 || (ns && !shifts)) return 1;
    for (uint64_t j = 0; j + 1 < nd; ++j) {
        const uint32_t k = dims[j], n = dims[j+1];
        if (!valid(m, n, k) || k > 131071 || (j < ns && shifts[j] > 30)) return 2;
        weights += (uint64_t)n * k;
        channels += n;
        if (weights > 16777216 || m * weights > 536870912 || channels > 1048560) return 2;
    }
    if (weights != nw || channels != nb) return 1;
    // Every partial sum, including the bias, must fit a signed 32-bit integer.
    for (uint64_t j = 0; j + 1 < nd; ++j) {
        const int32_t limit = INT32_MAX - (int32_t)dims[j] * 16384;
        for (uint32_t i = 0; i < dims[j+1]; ++i) {
            const int32_t v = bias[offset++];
            if (v < -limit || v > limit) return 2;
        }
    }
#ifdef RB_NVIDIA_STANDALONE
    if (allow_tensor > 2) return 1;
    if (allow_tensor == 2) {
        if (!TryAcquireSRWLockExclusive(&gate)) return 7;
        if (probe_state != READY) { ReleaseSRWLockExclusive(&gate); return 7; }
    } else
#endif
    { AcquireSRWLockExclusive(&gate); }
    void *old;
    int status = open_device();
    if (!status) {
        status = 5;
        for (unsigned i = 0; i < PLAN_COUNT && sequence < UINT64_MAX; ++i) {
            if (plans[i].id) continue;
            if (cu.push(context)) break;
            status = prepare(&plans[i], m, dims, (uint32_t)nd - 1, shifts, w, bias, allow_tensor != 0);
            cu.pop(&old);
            if (!status) { *id = plans[i].id = ++sequence; ++live; }
            break;
        }
    }
    ReleaseSRWLockExclusive(&gate);
    return status;
#else
    (void)m; (void)dims; (void)nd; (void)shifts; (void)ns;
    (void)w; (void)nw; (void)bias; (void)nb; (void)id;
    return 3;
#endif
}

#ifdef RB_NVIDIA_STANDALONE
uint32_t rb_cuda_prelinked(uint64_t id) {
    uint32_t active = 0;
    AcquireSRWLockExclusive(&gate);
    for (unsigned i = 0; id && i < PLAN_COUNT; ++i)
        if (plans[i].id == id) { active = (uint32_t)prelinked; break; }
    ReleaseSRWLockExclusive(&gate);
    return active;
}

uint32_t rb_cuda_tensor_layers(uint64_t id) {
    uint32_t count = 0;
    AcquireSRWLockExclusive(&gate);
    for (unsigned i = 0; id && i < PLAN_COUNT; ++i) {
        if (plans[i].id != id) continue;
        for (uint32_t j = 0; j < plans[i].depth; ++j) count += plans[i].layers[j].tensor;
        break;
    }
    ReleaseSRWLockExclusive(&gate);
    return count;
}
#endif

// 1 shape, 5 unknown plan, 6 the device failed. Output changes only on 0.
int32_t rb_nvidia_run(uint64_t id, const int8_t *x, uint64_t nx, int32_t *y, uint64_t ny) {
#ifdef _WIN32
    int status = 5;
    void *old;
    if (!id || !x || !y) return 1;
    AcquireSRWLockExclusive(&gate);
    for (unsigned i = 0; i < PLAN_COUNT; ++i) {
        Plan *p = &plans[i];
        if (p->id != id) continue;
        if (nx != (uint64_t)p->m * p->k || ny != (uint64_t)p->m * p->n) status = 1;
        else if (cu.push(context)) status = 6;
        else {
            status = execute(p, x, y);
            if (!status) probe_state = READY;
            cu.pop(&old);
        }
        break;
    }
    ReleaseSRWLockExclusive(&gate);
    return status;
#else
    (void)id; (void)x; (void)nx; (void)y; (void)ny;
    return 3;
#endif
}

void rb_nvidia_close(uint64_t id) {
#ifdef _WIN32
    void *old;
    if (!id) return;
    AcquireSRWLockExclusive(&gate);
    for (unsigned i = 0; i < PLAN_COUNT; ++i) {
        if (plans[i].id != id) continue;
        if (!cu.push(context)) { release_plan(&plans[i]); cu.pop(&old); }
        else memset(&plans[i], 0, sizeof(plans[i]));
        if (--live == 0 && trim_when_idle) shut_device();
        break;
    }
    ReleaseSRWLockExclusive(&gate);
#else
    (void)id;
#endif
}

// Release the device now, or as soon as the last live plan closes.
void rb_nvidia_trim(void) {
#ifdef _WIN32
    AcquireSRWLockExclusive(&gate);
    if (live) trim_when_idle = 1;
    else shut_device();
    ReleaseSRWLockExclusive(&gate);
#endif
}
