# Windows hardware compute

RabbitBlood adds an opt-in Direct3D 11 backend alongside the original [Blood](https://github.com/anomalyco/blood) GPU primitives. It supports reusable FP32 products and signed INT8 inference with automatic CPU/GPU selection. The original one-shot FP32 operations remain available.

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

## Reuse weights and choose a device

Include both `blas` and `gpu.d3d11` in the workspace. Give the caller the
`.Scheduler` capability and the same FFI opt-in as above. The default policy
is `.Auto`. Use `.Cpu` for predictable startup or `.Gpu` to require hardware.

```blood
namespace inference

pub fn main() -> u8 {
    provide { gpu.d3d11.Device, std.tasks.PoolTasks } {
        let weights = [-128i8, 127i8, 3i8, 1i8, 2i8, -1i8]
        let plan = gpu.d3d11.prepare_q8(1, 2, 3, weights) ?? return 1
        defer { gpu.d3d11.close_q8(move plan) }
        let sums = [0i32; 2]
        let scores = [0.0f32; 2]
        for x in [[1i8, -1i8, 2i8], [4i8, 5i8, 6i8]] {
            gpu.d3d11.project(mut plan, x, mut sums) ?? return 2
            gpu.d3d11.dequantize(sums, [0.5f32, 1.0f32], [1.0f32, 0.0f32], mut scores) ?? return 3
        }
        if scores[0] == 71.5f32 && scores[1] == 8.0f32 { 0 } else { 4 }
    }
}
```

* Signed INT8 uses symmetric quantization with zero point 0. Each M × K
  input is multiplied by the transpose of N × K weights. The result is M × N
  signed INT32. K is limited to 131,071 so even a full row of
  (−128) × (−128) products fits. The shader unpacks four signed bytes per
  word, padding partial words with zeros. Optional CPU dequantization
  applies one combined input/weight scale and one bias per output channel.
* FP32 uses `prepare_product(m, n, k, weights)` with **K × N** weights,
  `multiply(mut plan, x, mut out)` and `close_product(move plan)`.
* Each linear plan snapshots the weights. Close it once, preferably with
  `defer`. A hardware plan retains a device, compiled shader, weights,
  bindings, input, output and staging buffers. Each call uploads X and
  synchronously reads the result back. The driver controls physical placement.
  Up to 16 hardware plans may be live. Operations on prepared hardware plans
  are serialized. Automatic mode retains a host copy for recovery.
* Check `route(plan)` or `product_route(plan)` for `.Cpu`, `.Measuring` or
  `.Gpu`. Selection applies only to these prepared operations. Ordinary Blood
  loops and existing BLAS calls keep their current behavior.

Automatic mode keeps small products on CPU, including the example above.
For at least 4,096 output elements and 33,554,432 multiply-adds, calls 1–64
run on CPU. Call 65 opens the hardware device. Calls 65–68 return CPU results
and compare every GPU output, bitwise for FP32. Two of the three warmed
dispatches must save over 12.5% including transfers. A mismatch, unusable
timing or hardware failure selects CPU. Subsequent GPU errors retry on CPU
within the same call. Successful later dispatches skip the comparison.
New floating-point inputs can still round differently. Select `.Cpu` when
CPU-identical FP32 is required. Setup can dominate even dozens of calls,
and selection does not track later changes in system load.


## Run the hardware check

Use a Windows x64 native tools shell with Blood, Clang, LLD and the Windows SDK. From the workspace root, run the following commands with a new output directory.

```powershell
.\pkg\gpu\d3d11\Build-Smoke.ps1 -OutputDirectory .\gpu-out
.\gpu-out\RabbitBlood-GPU.exe
$LASTEXITCODE
```

The script links the C runtime statically. The executable needs Windows, a working graphics driver and hardware supporting [DirectCompute shader model 5](https://learn.microsoft.com/en-us/windows/win32/direct3d11/direct3d-11-advanced-stages-compute-shader). It uses the OS shader compiler and Direct3D runtime. There is no vendor SDK, CUDA, separate shader file or software rendering fallback. Exit zero verifies 51 hardware dispatches. The smoke program covers five vector lengths, five matrix shapes, four products with a captured right operand, 36 signed projections across nine tail sizes and the maximum signed accumulation length. It checks all output values and guards the variable-length outputs with sentinels.

The regular `blood build gpu.d3d11.smoke.main --release` path uses the normal Windows runtime linkage. One-shot operations open a private hardware device on the default adapter per call. Prepared operations reuse it until the plan closes or falls back.
