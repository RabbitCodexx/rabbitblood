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
    "cbuffer Shape : register(b0) { uint rows; uint cols; uint groups; float unused; };"
    "StructuredBuffer<uint> x : register(t0);"
    "StructuredBuffer<uint> w : register(t1);"
    "RWStructuredBuffer<int> dst : register(u0);"
    "int4 unpack4(uint v) { return int4(v<<24,v<<16,v<<8,v) >> 24; }"
    "[numthreads(16,16,1)] void project(uint3 id : SV_DispatchThreadID) {"
    "  if (id.x >= cols || id.y >= rows) return;"
    "  int total = 0;"
    "  for (uint p = 0; p < groups; ++p) {"
    "    int4 a = unpack4(x[id.y * groups + p]);"
    "    int4 b = unpack4(w[p * cols + id.x]);"
    "    int4 s = a * b;"
    "    total += s.x + s.y + s.z + s.w;"
    "  }"
    "  dst[id.y * cols + id.x] = total;"
    "}";

typedef struct {
    ID3D11Device *device;
    ID3D11DeviceContext *ctx;
    ID3D11ComputeShader *shader;
    ID3D11Buffer *input, *weights, *output, *readback, *constants;
    ID3D11ShaderResourceView *views[2];
    ID3D11UnorderedAccessView *uav;
    uint8_t *padded;
    UINT op, m, n, k;
    uint64_t id;
} Plan;

static void release_plan(Plan *p) {
    if (p->ctx) ID3D11DeviceContext_ClearState(p->ctx);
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

static int prepare(Plan *p, UINT op, UINT m, UINT n, UINT k, float scale, const void *b) {
    const UINT groups = (k + 3) / 4;
    const UINT width = op == 2 ? groups : (op == 0 ? n : k);
    const UINT bytes = m * n * 4;
    const UINT weight_bytes = (op == 2 ? groups : k) * n * 4;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ID3DBlob *code = NULL;
    const struct { UINT rows, cols, inner; float scale; } params = {m, n, width, scale};
    const char *entry = op == 2 ? "project" : (op ? "product" : "axpy");
    uint8_t *packed = NULL;
    int status = 3;
    p->op = op; p->m = m; p->n = n; p->k = k;
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1,
                            D3D11_SDK_VERSION, &p->device, NULL, &p->ctx));
    status = 4;
    CHECK(D3DCompile(op == 2 ? quantized : kernels,
                     op == 2 ? sizeof(quantized)-1 : sizeof(kernels)-1,
                     NULL, NULL, NULL, entry, "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3,
                     0, &code, NULL));
    CHECK(ID3D11Device_CreateComputeShader(p->device, ID3D10Blob_GetBufferPointer(code),
          ID3D10Blob_GetBufferSize(code), NULL, &p->shader));
    status = 5;
    if (op == 2) {
        if (k % 4 != 0) {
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
        b = packed;
    }
    CHECK(buffer(p->device, sizeof(params), D3D11_BIND_CONSTANT_BUFFER, &params, &p->constants));
    CHECK(buffer(p->device, m * width * 4, D3D11_BIND_SHADER_RESOURCE, NULL, &p->input));
    CHECK(buffer(p->device, weight_bytes, D3D11_BIND_SHADER_RESOURCE, b, &p->weights));
    CHECK(buffer(p->device, bytes, D3D11_BIND_UNORDERED_ACCESS, NULL, &p->output));
    CHECK(buffer(p->device, bytes, 0, NULL, &p->readback));
    CHECK(ID3D11Device_CreateShaderResourceView(p->device, (ID3D11Resource *)p->input,
                                                NULL, &p->views[0]));
    CHECK(ID3D11Device_CreateShaderResourceView(p->device, (ID3D11Resource *)p->weights,
                                                NULL, &p->views[1]));
    CHECK(ID3D11Device_CreateUnorderedAccessView(p->device, (ID3D11Resource *)p->output, NULL, &p->uav));
    ID3D11DeviceContext_CSSetShader(p->ctx, p->shader, NULL, 0);
    ID3D11DeviceContext_CSSetConstantBuffers(p->ctx, 0, 1, &p->constants);
    ID3D11DeviceContext_CSSetShaderResources(p->ctx, 0, 2, p->views);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(p->ctx, 0, 1, &p->uav, NULL);
    status = 0;
cleanup:
    free(packed);
    DROP(code);
    if (status) release_plan(p);
    return status;
}

static int execute(Plan *p, const void *x, void *out) {
    ID3D11DeviceContext *ctx = p->ctx;
    D3D11_MAPPED_SUBRESOURCE mapped = {0};
    const UINT width = p->op == 0 ? p->n : p->k;
    const UINT stride = p->op == 2 ? (width + 3) & ~3u : width * 4;
    if (p->padded) {
        for (UINT row = 0; row < p->m; ++row)
            memcpy(p->padded + row * stride, (const uint8_t *)x + row * width, width);
        x = p->padded;
    }
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)p->input, 0, NULL, x, 0, 0);
    ID3D11DeviceContext_Dispatch(ctx, p->op ? (p->n+15)/16 : (p->n+255)/256,
                                 p->op ? (p->m+15)/16 : 1, 1);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)p->readback, (ID3D11Resource *)p->output);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)p->readback, 0,
                                       D3D11_MAP_READ, 0, &mapped))) return 6;
    int status = 6;
    if (mapped.pData && SUCCEEDED(ID3D11Device_GetDeviceRemovedReason(p->device))) {
        memcpy(out, mapped.pData, p->m * p->n * 4);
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
static SRWLOCK gate = SRWLOCK_INIT;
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
    int status = prepare(&p, op, m, n, k, scale, b);
    if (status) return status;
    status = execute(&p, a, out);
    release_plan(&p);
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
        status = prepare(&plans[i], op, m, n, k, 1, b);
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
        if (p->op != op || nx != (uint64_t)p->m*p->k || no != (uint64_t)p->m*p->n) status = 1;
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
