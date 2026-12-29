// Only the Windows SDK and the OS graphics runtime are used here.
#include <stdint.h>
#ifdef _WIN32
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <d3d11.h>
#include <d3dcompiler.h>
#include <string.h>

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
#endif

int32_t rb_d3d11_compute(uint32_t op, uint32_t m, uint32_t n, uint32_t k, float scale,
                         const float *a, uint64_t na, const float *b, uint64_t nb,
                         float *out, uint64_t no) {
    if (!a || !b || !out || op > 1 || !m || !n || !k) return 1;
    if (op == 0) {
        if (m != 1 || k != 1 || na != n || nb != n || no != n) return 1;
        if (n > 65535u * 256) return 2;
    } else {
        if (na != (uint64_t)m*k || nb != (uint64_t)k*n || no != (uint64_t)m*n) return 1;
        if (m > 65535u * 16 || n > 65535u * 16 || no > 536870912u/k ||
            na > 16777216 || nb > 16777216 || no > 16777216) return 2;
    }
#ifndef _WIN32
    (void)scale;
    return 3;
#else
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    ID3D11ComputeShader *shader = NULL;
    ID3DBlob *code = NULL;
    ID3D11Buffer *inputs[2] = {0}, *output = NULL, *readback = NULL, *constants = NULL;
    ID3D11ShaderResourceView *views[2] = {0};
    ID3D11UnorderedAccessView *uav = NULL;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    const struct { uint32_t rows, cols, inner; float scale; } params = {m, n, k, scale};
    D3D11_MAPPED_SUBRESOURCE mapped = {0};
    const UINT bytes = (UINT)(no * sizeof(float));
    int32_t status = 3;
    // Never silently substitute WARP or a CPU implementation.
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1,
                            D3D11_SDK_VERSION, &dev, NULL, &ctx));
    status = 4;
    CHECK(D3DCompile(kernels, sizeof(kernels)-1, NULL, NULL, NULL, op ? "product" : "axpy",
                     "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, NULL));
    CHECK(ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(code),
          ID3D10Blob_GetBufferSize(code), NULL, &shader));
    status = 5;
    CHECK(buffer(dev, sizeof(params), D3D11_BIND_CONSTANT_BUFFER, &params, &constants));
    CHECK(buffer(dev, (UINT)(na * sizeof(float)), D3D11_BIND_SHADER_RESOURCE, a, &inputs[0]));
    CHECK(buffer(dev, (UINT)(nb * sizeof(float)), D3D11_BIND_SHADER_RESOURCE, b, &inputs[1]));
    CHECK(buffer(dev, bytes, D3D11_BIND_UNORDERED_ACCESS, NULL, &output));
    CHECK(buffer(dev, bytes, 0, NULL, &readback));
    for (unsigned i = 0; i < 2; i++) {
        CHECK(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)inputs[i],
                                                   NULL, &views[i]));
    }
    CHECK(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)output, NULL, &uav));
    ID3D11DeviceContext_CSSetShader(ctx, shader, NULL, 0);
    ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &constants);
    ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 2, views);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &uav, NULL);
    ID3D11DeviceContext_Dispatch(ctx, op ? (n+15)/16 : (n+255)/256, op ? (m+15)/16 : 1, 1);
    ID3D11DeviceContext_ClearState(ctx);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)readback, (ID3D11Resource *)output);
    status = 6;
    CHECK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)readback, 0, D3D11_MAP_READ, 0, &mapped));
    if (mapped.pData && SUCCEEDED(ID3D11Device_GetDeviceRemovedReason(dev))) {
        memcpy(out, mapped.pData, bytes);
        status = 0;
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)readback, 0);
cleanup:
    DROP(ctx);
    DROP(uav);
    DROP(views[1]);
    DROP(views[0]);
    DROP(constants);
    DROP(readback);
    DROP(output);
    DROP(inputs[1]);
    DROP(inputs[0]);
    DROP(shader);
    DROP(code);
    DROP(dev);
    return status;
#endif
}
