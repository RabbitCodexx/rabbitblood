// Only the Windows SDK and the OS graphics runtime are used here.
#include <stdint.h>
#ifdef _WIN32
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <d3d11.h>
#include <d3dcompiler.h>
#include <string.h>
#include <stdlib.h>

static const char kernels[] =
    "cbuffer Shape : register(b0) { uint rows; uint cols; uint inner; float scale; };"
    "StructuredBuffer<float> a : register(t0);"
    "StructuredBuffer<float> b : register(t1);"
    "RWStructuredBuffer<float> dst : register(u0);"
    "[numthreads(256,1,1)] void axpy(uint3 id : SV_DispatchThreadID) {"
    "  if (id.x < cols) dst[id.x] = scale * a[id.x] + b[id.x];"
    "}"
    "groupshared float leftTile[16][16];"
    "groupshared float rightTile[16][16];"
    "[numthreads(16,16,1)] void product(uint3 id : SV_DispatchThreadID,"
    "                                     uint3 t : SV_GroupThreadID) {"
    "  float acc = 0;"
    "  for (uint p = 0; p < inner; p += 16) {"
    "    float x = 0, y = 0;"
    "    if (id.y < rows && p+t.x < inner) x = a[id.y*inner+p+t.x];"
    "    if (id.x < cols && p+t.y < inner) y = b[(p+t.y)*cols+id.x];"
    "    leftTile[t.y][t.x] = x;"
    "    rightTile[t.y][t.x] = y;"
    "    GroupMemoryBarrierWithGroupSync();"
    "    [unroll] for (uint i = 0; i < 16; ++i)"
    "      acc += leftTile[t.y][i] * rightTile[i][t.x];"
    "    GroupMemoryBarrierWithGroupSync();"
    "  }"
    "  if (id.x < cols && id.y < rows) dst[id.y*cols+id.x] = acc;"
    "}";

static HRESULT buffer(ID3D11Device *device, UINT bytes, UINT bind,
                      const void *data, ID3D11Buffer **out) {
    D3D11_BUFFER_DESC desc = {0};
    desc.ByteWidth = bytes;
    desc.BindFlags = bind;
    if (bind == 0) {
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    } else if (bind != D3D11_BIND_CONSTANT_BUFFER) {
        desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        desc.StructureByteStride = sizeof(float);
    }
    D3D11_SUBRESOURCE_DATA src = {0};
    src.pSysMem = data;
    return ID3D11Device_CreateBuffer(device, &desc, data ? &src : NULL, out);
}

#define DROP(p) do { if (p) (p)->lpVtbl->Release(p); } while (0)
#define CHECK(call) do { if (FAILED(call)) goto cleanup; } while (0)
// The operands are signed bytes, packed in groups of four with zero padding.
// Shader Model 5 has integer arithmetic but no vendor-specific DP4A dependency.
static const char quantized[] =
    "cbuffer Shape : register(b0) { uint rows; uint cols; uint groups; float shift; uint biased; };"
    "StructuredBuffer<uint> x : register(t0);"
    "StructuredBuffer<uint> w : register(t1);"
    "RWStructuredBuffer<int> dst : register(u0);"
    "int4 unpack4(uint v) { return int4(v<<24,v<<16,v<<8,v) >> 24; }"
    "int projection(uint2 id) {"
    "  int4 total = 0;"
    "  for (uint p = 0; p < groups; ++p) {"
    "    int4 a = unpack4(x[id.y * groups + p]);"
    "    int4 b = unpack4(w[p * cols + id.x]);"
    "    total += a * b;"
    "  }"
    "  int sum = total.x + total.y + total.z + total.w;"
    "  if (biased) sum += asint(w[groups * cols + id.x]);"
    "  return sum;"
    "}"
    "[numthreads(16,16,1)] void project(uint3 id : SV_DispatchThreadID) {"
    "  if (id.x < cols && id.y < rows) dst[id.y * cols + id.x] = projection(id.xy);"
    "}"
    "groupshared uint tile[256];"
    "[numthreads(16,16,1)] void activate(uint3 id : SV_DispatchThreadID, uint lane : SV_GroupIndex) {"
    "  uint v = 0;"
    "  if (id.x < cols && id.y < rows)"
    "    v = min((uint)max(projection(id.xy), 0) >> (uint)shift, 127u);"
    "  tile[lane] = v;"
    "  GroupMemoryBarrierWithGroupSync();"
    "  if ((lane & 3) == 0 && id.y < rows && id.x < cols)"
    "    dst[id.y * ((cols+3)/4) + id.x/4] = tile[lane] | (tile[lane+1]<<8)"
    "      | (tile[lane+2]<<16) | (tile[lane+3]<<24);"
    "}";

// One bounded device and one shader per entry point. The same exclusive
// lock covers resource changes and immediate-context use, including one-shots.
// Plans retain their own references so trimming never invalidates a live plan.
static SRWLOCK gate = SRWLOCK_INIT;
static ID3D11Device *shared_device;
static ID3D11DeviceContext *shared_ctx;
static ID3D11ComputeShader *shaders[4];

// Access only under gate. A cold probe never waits for a busy context.
enum { COLD, QUEUED, READY, FAILED_PROBE };
static int probe_state;

static void trim_cache(void) {
    probe_state = COLD;
    for (unsigned i = 0; i < 4; ++i) { DROP(shaders[i]); shaders[i] = NULL; }
    DROP(shared_ctx);
    DROP(shared_device);
    shared_ctx = NULL;
    shared_device = NULL;
}

typedef struct Plan {
    struct Plan *tail;
    ID3D11Device *device;
    ID3D11DeviceContext *ctx;
    ID3D11ComputeShader *shader;
    ID3D11Buffer *input, *weights, *output, *readback, *constants;
    ID3D11ShaderResourceView *views[2];
    ID3D11UnorderedAccessView *uav;
    uint8_t *padded;
    UINT op, m, n, k, contract;
    uint64_t id;
} Plan;

static void release_plan(Plan *p) {
    if (p->tail) { release_plan(p->tail); free(p->tail); }
    free(p->padded);
    DROP(p->ctx);
    DROP(p->uav);
    DROP(p->views[1]);
    DROP(p->views[0]);
    DROP(p->constants);
    DROP(p->readback);
    DROP(p->output);
    DROP(p->weights);
    DROP(p->input);
    DROP(p->shader);
    DROP(p->device);
    memset(p, 0, sizeof(*p));
}

static int prepare(Plan *p, UINT op, UINT m, UINT n, UINT k, float scale, const void *b, ID3D11Buffer *previous, const int32_t *bias) {
    const UINT groups = (k + 3) / 4;
    const UINT width = op >= 2 ? groups : (op == 0 ? n : k);
    const UINT bytes = m * (op == 3 ? (n + 3) / 4 : n) * 4;
    const UINT weight_bytes = ((op >= 2 ? groups : k) + (bias != NULL)) * n * 4;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ID3DBlob *code = NULL;
    const struct { UINT rows, cols, inner; float scale; UINT biased, pad[3]; } params =
        {m, n, width, scale, bias != NULL, {0}};
    const char *entries[] = {"axpy", "product", "project", "activate"};
    uint8_t *packed = NULL;
    int status = 3;
    p->contract = p->op = op; p->m = m; p->n = n; p->k = k;
    if (shared_device && FAILED(ID3D11Device_GetDeviceRemovedReason(shared_device))) {
        trim_cache();
        if (previous) goto cleanup;
    }
    if (!shared_device) {
        CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1,
                                D3D11_SDK_VERSION, &shared_device, NULL, &shared_ctx));
    }
    p->device = shared_device;
    p->ctx = shared_ctx;
    ID3D11Device_AddRef(p->device);
    ID3D11DeviceContext_AddRef(p->ctx);
    status = 4;
    if (!shaders[op]) {
        CHECK(D3DCompile(op >= 2 ? quantized : kernels,
                         op >= 2 ? sizeof(quantized)-1 : sizeof(kernels)-1,
                         NULL, NULL, NULL, entries[op], "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3,
                         0, &code, NULL));
        CHECK(ID3D11Device_CreateComputeShader(p->device, ID3D10Blob_GetBufferPointer(code),
              ID3D10Blob_GetBufferSize(code), NULL, &shaders[op]));
    }
    p->shader = shaders[op];
    ID3D11ComputeShader_AddRef(p->shader);
    status = 5;
    if (op >= 2) {
        if (!previous && k % 4 != 0) {
            p->padded = (uint8_t *)calloc(m * width, 4);
            if (!p->padded) goto cleanup;
        }
        // Adjacent lanes read adjacent packed groups for different channels.
        packed = (uint8_t *)calloc(weight_bytes, 1);
        if (!packed) goto cleanup;
        for (UINT col = 0; col < n; ++col) {
            for (UINT j = 0; j < groups; ++j) {
                UINT left = k - j * 4;
                memcpy(packed + (j * n + col) * 4, (const uint8_t *)b + col * k + j * 4,
                       left < 4 ? left : 4);
            }
        }
        // An extra channel row stores signed biases. No extra shader view or upload.
        if (bias) memcpy(packed + groups * n * 4, bias, n * 4);
        b = packed;
    }
    CHECK(buffer(p->device, sizeof(params), D3D11_BIND_CONSTANT_BUFFER, &params, &p->constants));
    if (previous) {
        p->input = previous;
        ID3D11Buffer_AddRef(previous);
    } else {
        CHECK(buffer(p->device, m * width * 4, D3D11_BIND_SHADER_RESOURCE, NULL, &p->input));
    }
    CHECK(buffer(p->device, weight_bytes, D3D11_BIND_SHADER_RESOURCE, b, &p->weights));
    UINT bind = D3D11_BIND_UNORDERED_ACCESS;
    if (op == 3) bind |= D3D11_BIND_SHADER_RESOURCE;
    CHECK(buffer(p->device, bytes, bind, NULL, &p->output));
    if (op != 3) CHECK(buffer(p->device, bytes, 0, NULL, &p->readback));
    CHECK(ID3D11Device_CreateShaderResourceView(p->device, (ID3D11Resource *)p->input,
                                                NULL, &p->views[0]));
    CHECK(ID3D11Device_CreateShaderResourceView(p->device, (ID3D11Resource *)p->weights,
                                                NULL, &p->views[1]));
    CHECK(ID3D11Device_CreateUnorderedAccessView(p->device, (ID3D11Resource *)p->output, NULL, &p->uav));
    status = 0;
cleanup:
    free(packed);
    DROP(code);
    if (status) release_plan(p);
    return status;
}

static void dispatch(Plan *p) {
    ID3D11DeviceContext *ctx = p->ctx;
    ID3D11ShaderResourceView *none[2] = {0};
    ID3D11UnorderedAccessView *empty = NULL;
    ID3D11DeviceContext_CSSetShader(ctx, p->shader, NULL, 0);
    ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &p->constants);
    ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 2, p->views);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &p->uav, NULL);
    ID3D11DeviceContext_Dispatch(ctx, p->op ? (p->n+15)/16 : (p->n+255)/256,
                                 p->op ? (p->m+15)/16 : 1, 1);
    // End both bindings before the same resource changes from UAV to SRV.
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &empty, NULL);
    ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 2, none);
}

static int execute(Plan *p, const void *x, void *out) {
    ID3D11DeviceContext *ctx = p->ctx;
    D3D11_MAPPED_SUBRESOURCE mapped = {0};
    const UINT width = p->op == 0 ? p->n : p->k;
    const UINT stride = p->op >= 2 ? (width + 3) & ~3u : width * 4;
    if (p->padded) {
        for (UINT row = 0; row < p->m; ++row)
            memcpy(p->padded + row * stride, (const uint8_t *)x + row * width, width);
        x = p->padded;
    }
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)p->input, 0, NULL, x, 0, 0);
    dispatch(p);
    while (p->tail) { p = p->tail; dispatch(p); }
    ID3D11DeviceContext_ClearState(ctx);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)p->readback, (ID3D11Resource *)p->output);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)p->readback, 0,
                                       D3D11_MAP_READ, 0, &mapped))) return 6;
    int status = 6;
    if (mapped.pData && SUCCEEDED(ID3D11Device_GetDeviceRemovedReason(p->device))) {
        memcpy(out, mapped.pData, p->m * p->n * 4);
        if (p->device == shared_device) probe_state = READY;
        status = 0;
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)p->readback, 0);
    return status;
}

// Blood owns linear handles. Native entry points independently reject stale
// IDs and never interpret an integer supplied by the program as a pointer.
#define PLAN_COUNT 16
static Plan plans[PLAN_COUNT];
static uint64_t sequence;
#endif

static int valid(uint32_t m, uint32_t n, uint32_t k) {
    return m && n && k && m <= 65535u * 16 && n <= 65535u * 16 &&
        (uint64_t)m*k <= 16777216 && (uint64_t)k*n <= 16777216 &&
        (uint64_t)m*n <= 16777216 && (uint64_t)m*n <= 536870912u/k;
}

int32_t rb_d3d11_compute(uint32_t op, uint32_t m, uint32_t n, uint32_t k, float scale,
                         const float *a, uint64_t na, const float *b, uint64_t nb,
                         float *out, uint64_t no) {
    if (!a || !b || !out || op > 1 || !m || !n || !k) return 1;
    if (op == 0) {
        if (m != 1 || k != 1 || na != n || nb != n || no != n) return 1;
        if (n > 65535u * 256) return 2;
    } else {
        if (na != (uint64_t)m*k || nb != (uint64_t)k*n || no != (uint64_t)m*n) return 1;
        if (!valid(m,n,k)) return 2;
    }
#ifdef _WIN32
    Plan p = {0};
    AcquireSRWLockExclusive(&gate);
    int status = prepare(&p, op, m, n, k, scale, b, NULL, NULL);
    if (!status) status = execute(&p, a, out);
    release_plan(&p);
    ReleaseSRWLockExclusive(&gate);
    return status;
#else
    (void)scale;
    return 3;
#endif
}

static int create(uint32_t op, uint32_t m, uint32_t n, uint32_t k, const void *b,
                  uint64_t nb, uint64_t *id) {
    if (!id || !b || nb != (uint64_t)n*k) return 1;
    if (!valid(m,n,k) || (op == 2 && k > 131071)) return 2;
#ifdef _WIN32
    int status = 5;
    AcquireSRWLockExclusive(&gate);
    for (unsigned i = 0; i < PLAN_COUNT && sequence < UINT64_MAX; ++i) {
        if (plans[i].id) continue;
        status = prepare(&plans[i], op, m, n, k, 1, b, NULL, NULL);
        if (!status) *id = plans[i].id = ++sequence;
        break;
    }
    ReleaseSRWLockExclusive(&gate);
    return status;
#else
    return 3;
#endif
}

static int forward(uint32_t op, uint64_t id, const void *x, uint64_t nx, void *out, uint64_t no) {
    if (!id || !x || !out) return 1;
#ifdef _WIN32
    int status = 5;
    AcquireSRWLockExclusive(&gate);
    for (unsigned i = 0; i < PLAN_COUNT; ++i) {
        Plan *p = &plans[i];
        if (p->id != id) continue;
        Plan *last = p;
        while (last->tail) last = last->tail;
        if (p->contract != op || nx != (uint64_t)p->m*p->k || no != (uint64_t)p->m*last->n) status = 1;
        else status = execute(p, x, out);
        break;
    }
    ReleaseSRWLockExclusive(&gate);
    return status;
#else
    (void)op; (void)nx; (void)no;
    return 3;
#endif
}

int32_t rb_d3d11_open_i8(uint32_t m, uint32_t n, uint32_t k, const int8_t *w, uint64_t len, uint64_t *id) {
    return create(2, m, n, k, w, len, id);
}
int32_t rb_d3d11_open_f32(uint32_t m, uint32_t n, uint32_t k, const float *w, uint64_t len, uint64_t *id) {
    return create(1, m, n, k, w, len, id);
}
int32_t rb_d3d11_step_i8(uint64_t id, const int8_t *x, uint64_t nx, int32_t *y, uint64_t ny) {
    return forward(2, id, x, nx, y, ny);
}
int32_t rb_d3d11_step_f32(uint64_t id, const float *x, uint64_t nx, float *y, uint64_t ny) {
    return forward(1, id, x, nx, y, ny);
}
void rb_d3d11_close(uint64_t id) {
#ifdef _WIN32
    if (!id) return;
    AcquireSRWLockExclusive(&gate);
    for (unsigned i = 0; i < PLAN_COUNT; ++i) {
        if (plans[i].id == id) { release_plan(&plans[i]); break; }
    }
    ReleaseSRWLockExclusive(&gate);
#else
    (void)id;
#endif
}

// Versioned graph contract. The generic entry declines acceleration on
// compilers without the Windows lowering. Explicit GPU requests go direct.
#define MLP_ARGS uint32_t m, uint32_t h, uint32_t n, uint32_t k, uint32_t shift, \
                 const int8_t *a, uint64_t na, const int8_t *b, uint64_t nb, uint64_t *id

int32_t rb_auto_mlp_i8_v1(MLP_ARGS) {
    (void)m; (void)h; (void)n; (void)k; (void)shift;
    (void)a; (void)na; (void)b; (void)nb; (void)id;
    return 3;
}

int32_t rb_d3d11_mlp_i8_v1(MLP_ARGS) {
    if (!id || !a || !b || na != (uint64_t)h*k || nb != (uint64_t)n*h) return 1;
    if (!valid(m,h,k) || !valid(m,n,h) || shift > 30 || k > 131071 || h > 131071) return 2;
#ifdef _WIN32
    int status = 5;
    AcquireSRWLockExclusive(&gate);
    for (unsigned i = 0; i < PLAN_COUNT && sequence < UINT64_MAX; ++i) {
        Plan *p = &plans[i];
        if (p->id) continue;
        status = prepare(p, 3, m, h, k, (float)shift, a, NULL, NULL);
        if (status) break;
        p->tail = (Plan *)calloc(1, sizeof(Plan));
        status = p->tail ? prepare(p->tail, 2, m, n, h, 0, b, p->output, NULL) : 5;
        if (status) release_plan(p);
        else *id = p->id = ++sequence;
        break;
    }
    ReleaseSRWLockExclusive(&gate);
    return status;
#else
    return 3;
#endif
}
#undef MLP_ARGS

int32_t rb_d3d11_infer_i8(uint64_t id, const int8_t *x, uint64_t nx, int32_t *y, uint64_t ny) {
    return forward(3, id, x, nx, y, ny);
}

void rb_d3d11_trim(void) {
#ifdef _WIN32
    AcquireSRWLockExclusive(&gate);
    trim_cache();
    ReleaseSRWLockExclusive(&gate);
#endif
}

// The worker uses a private one-element fixture, never an application buffer.
// Pin a hosting DLL while the worker can execute its code. The executable
// itself lives until process exit. Only one start can be pending at a time.
#ifdef _WIN32
static DWORD WINAPI prime_device(void *owner) {
    AcquireSRWLockExclusive(&gate);
    if (probe_state == QUEUED) {
        Plan p = {0};
        int8_t x = -7;
        int32_t y = 0;
        // Prime the activation and final projection together. The first
        // activation can otherwise compile on the first measured request.
        int status = prepare(&p, 3, 1, 1, 1, 0, &x, NULL, NULL);
        if (!status) {
            p.tail = (Plan *)calloc(1, sizeof(Plan));
            status = p.tail ? prepare(p.tail, 2, 1, 1, 1, 0, &x, p.output, NULL) : 5;
        }
        if (!status) status = execute(&p, &x, &y);
        release_plan(&p);
        probe_state = (!status && y == -343) ? READY : FAILED_PROBE;
    }
    ReleaseSRWLockExclusive(&gate);
    if (owner) FreeLibraryAndExitThread((HMODULE)owner, 0);
    return 0;
}
#endif

// 0 ready, 7 pending, other codes mean the caller stays on CPU.
int32_t rb_d3d11_prime(void) {
#ifdef _WIN32
    if (!TryAcquireSRWLockExclusive(&gate)) return 7;
    if (probe_state == COLD) {
        HMODULE owner = NULL;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                               (LPCWSTR)&prime_device, &owner)) {
            if (owner == GetModuleHandleW(NULL)) owner = NULL;
            probe_state = QUEUED;
            HANDLE worker = CreateThread(NULL, 0, prime_device, owner, 0, NULL);
            if (worker) CloseHandle(worker);
            else {
                if (owner) FreeLibrary(owner);
                probe_state = FAILED_PROBE;
            }
        } else probe_state = FAILED_PROBE;
    }
    int status = (probe_state == READY) ? 0 : (probe_state == QUEUED ? 7 : 3);
    ReleaseSRWLockExclusive(&gate);
    return status;
#else
    return 3;
#endif
}

#define DENSE_ARGS uint32_t m, const uint32_t *dims, uint64_t nd, \
                   const uint32_t *shifts, uint64_t ns, const int8_t *w, uint64_t nw, \
                   const int32_t *bias, uint64_t nb, uint64_t *id

int32_t rb_auto_dense_i8_v1(DENSE_ARGS) {
    (void)m; (void)dims; (void)nd; (void)shifts; (void)ns;
    (void)w; (void)nw; (void)bias; (void)nb; (void)id;
    return 3;
}

int32_t rb_d3d11_dense_i8_v1(DENSE_ARGS) {
    if (!dims || !w || !bias || !id || nd < 2 || nd > 9 || ns != nd-2 || (ns && !shifts)) return 1;
    uint64_t weights = 0, channels = 0;
    for (uint64_t j = 0; j+1 < nd; ++j) {
        uint32_t k = dims[j], n = dims[j+1];
        if (!valid(m,n,k) || k > 131071 || (j < ns && shifts[j] > 30)) return 2;
        weights += (uint64_t)n*k;
        channels += n;
        if (weights > 16777216 || m*weights > 536870912 || channels > 1048560) return 2;
    }
    if (weights != nw || channels != nb) return 1;
    uint64_t offset = 0;
    for (uint64_t j = 0; j+1 < nd; ++j) {
        int32_t limit = INT32_MAX - (int32_t)dims[j] * 16384;
        for (uint32_t i = 0; i < dims[j+1]; ++i) {
            int32_t v = bias[offset++];
            if (v < -limit || v > limit) return 2;
        }
    }
#ifdef _WIN32
    int status = 5;
    AcquireSRWLockExclusive(&gate);
    for (unsigned i = 0; i < PLAN_COUNT && sequence < UINT64_MAX; ++i) {
        Plan *head = &plans[i], *p = head;
        if (p->id) continue;
        ID3D11Buffer *previous = NULL;
        for (uint64_t j = 0; j+1 < nd; ++j) {
            UINT k = dims[j], n = dims[j+1];
            status = prepare(p, j < ns ? 3 : 2, m, n, k, j < ns ? (float)shifts[j] : 0,
                             w, previous, bias);
            if (status || j == ns) break;
            previous = p->output;
            p->tail = (Plan *)calloc(1, sizeof(Plan));
            if (!p->tail) { status = 5; break; }
            p = p->tail;
            w += n*k;
            bias += n;
        }
        if (status) release_plan(head);
        else { head->contract = 4; *id = head->id = ++sequence; }
        break;
    }
    ReleaseSRWLockExclusive(&gate);
    return status;
#else
    return 3;
#endif
}
#undef DENSE_ARGS

int32_t rb_d3d11_run_dense(uint64_t id, const int8_t *x, uint64_t nx, int32_t *y, uint64_t ny) {
    return forward(4, id, x, nx, y, ny);
}
