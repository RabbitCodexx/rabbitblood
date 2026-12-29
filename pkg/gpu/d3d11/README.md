# Windows hardware compute

RabbitBlood adds an opt-in Direct3D 11 backend alongside the original [Blood](https://github.com/anomalyco/blood) GPU primitives. It provides two synchronous FP32 operations. It does not replace the portable simulator or automatically redirect CPU code.

* `axpy(scale, x, y, mut out)` computes the scaled vector sum.
* `matmul(m, n, k, a, b, mut out)` multiplies packed row-major M × K and K × N inputs into an M × N output. The shader stages 16 × 16 tiles in group-shared memory. Threads at the edges still participate in both barriers.

## Use from Blood

Add `Dep { name: "gpu.d3d11", allow_ffi: true }` to the caller's dependencies. The package must be a member of the workspace. The native code executes with the host process's privileges.

```blood
namespace example

pub fn main() -> u8 {
    provide { gpu.d3d11.Device } {
        let x = [1.0f32, 2.0f32]
        let y = [3.0f32, 4.0f32]
        let out = [0.0f32; 2]
        gpu.d3d11.axpy(2.0f32, x, y, mut out) ?? return 1
        if out[0] == 5.0f32 && out[1] == 8.0f32 { 0 } else { 2 }
    }
}
```

Both operations require exact slice lengths and an independent output. Empty vectors succeed without dispatch. Matrix dimensions must be positive. Each matrix is limited to 16,777,216 elements, the output dimensions to 1,048,560 each and the product to 536,870,912 multiply-adds. The vector limit is 16,776,960 elements. Validation and device errors leave output unchanged. Floating-point contraction and denormal handling can differ from CPU results.

## Run the hardware check

Use a Windows x64 native tools shell with Blood, Clang, LLD and the Windows SDK. From the workspace root, run the following commands with a new output directory.

```powershell
.\pkg\gpu\d3d11\Build-Smoke.ps1 -OutputDirectory .\gpu-out
.\gpu-out\RabbitBlood-GPU.exe
$LASTEXITCODE
```

The script links the C runtime statically. The executable needs Windows, a working graphics driver and hardware supporting [DirectCompute shader model 5](https://learn.microsoft.com/en-us/windows/win32/direct3d11/direct3d-11-advanced-stages-compute-shader). It uses the OS shader compiler and Direct3D runtime. There is no vendor SDK, CUDA, separate shader file or software rendering fallback. Exit zero means all five vector lengths and five matrix shapes matched the CPU reference, including untouched output sentinels. Codes 1 and 4 indicate vector or matrix dispatch failure, 2 and 5 indicate wrong values, and 3 and 6 indicate a changed sentinel.

The regular `blood build gpu.d3d11.smoke.main --release` path uses Blood's normal Windows runtime linkage. The C shim creates a private hardware device on the default adapter, compiles one fixed kernel, uploads inputs, dispatches, reads results and releases resources per call. There is no persistent GPU state. Setup and transfer costs can dominate small operations. No GPU speedup is assumed.
