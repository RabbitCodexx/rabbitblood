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
run on CPU for single projections and products. Call 65 starts a background
probe. When ready, the next four calls return CPU results and compare every
GPU output, bitwise for FP32. Two of the three warmed
dispatches must save over 12.5% including transfers. A mismatch, unusable
timing or hardware failure selects CPU. Subsequent GPU errors retry on CPU
within the same call. Successful later dispatches skip the comparison.
New floating-point inputs can still round differently. Select `.Cpu` when
CPU-identical FP32 is required. Setup can dominate even dozens of calls,
and selection does not track later changes in system load.


## Two-layer inference without CUDA

`prepare_mlp(m, h, n, k, shift, first, second)` describes one fixed-shape
INT8 network. Use the same workspace, FFI opt-in and providers as above.

```blood
let first = [2i8, -1i8, -4i8, 5i8, 127i8, 127i8]
let second = [2i8, 1i8, -1i8]
let net = gpu.d3d11.prepare_mlp(1, 3, 1, 2, 1, first, second) ?? return 1
defer { gpu.d3d11.close_mlp(move net) }
let scores = [0i32; 1]
gpu.d3d11.infer(mut net, [3i8, 1i8], mut scores) ?? return 2
if scores[0] != -123 { return 3 }
```

For M × K inputs, provide H × K then N × H signed byte weights. Each
projection uses an INT32 accumulator. The hidden activation clamps negative
sums to zero, shifts right by 0–30 bits, then saturates at 127. The last
layer returns M × N INT32 scores. Both K and H must fit the signed
accumulation bound. This operation has no bias or arbitrary model loader.

RabbitBlood's Windows x64 LLVM backend maps the versioned automatic graph
entry to the Direct3D implementation. The portable entry declines GPU
execution and leaves the CPU reference in control. This lowering requires
the opt-in package. If either layer meets the size thresholds, the
automatic policy starts probing on call 8 and measures the whole network
once ready. Inspect `mlp_route(net)` or pass a final `.Cpu`
or `.Gpu` argument to force a route. The tiny example stays on CPU.

On GPU the first dispatch applies the activation and packs four hidden
bytes per word. The second reads that same buffer after its writable
binding is removed. Only input and final scores cross the host boundary
per inference. Device weights are uploaded once per plan. This uses
the Windows D3D11 runtime and installed hardware driver, without the
CUDA Toolkit, cuBLAS or a CUDA runtime dependency.

## Biased dense inference on Windows x64

Use `prepare_dense` for one to eight affine layers. Provide the widths
including the input, one right shift per hidden layer, all signed INT8
weight rows in layer order, and one signed INT32 bias per output channel
in layer order. This fragment uses the same providers as above.

```blood
let dims = [2u32, 1u32, 1u32, 1u32]
let w = [2i8, -1i8, 3i8, -4i8]
let bias = [3i32, -2i32, 1i32]
let net = gpu.d3d11.prepare_dense(2, dims, [1u32, 1u32], w, bias) ?? return 1
defer { gpu.d3d11.close_dense(move net) }
let scores = [0i32; 2]
gpu.d3d11.predict(mut net, [3i8, 1i8, -3i8, 1i8], mut scores) ?? return 2
if scores[0] != -19 || scores[1] != 1 { return 3 }
```

For each layer, add its bias to the dot product. Each hidden layer applies
ReLU, shifts right by 0–30 bits and saturates at 127. The last layer returns
signed INT32 scores without activation. Each hidden buffer stays on the
device and is rebound for the next shader. Both implementations require
`abs(bias) <= 2147483647 - 16384 * input_width`. A plan accepts at most
16,777,216 weights, 1,048,560 total channels and 536,870,912 multiply-adds
per batch. These limits also apply when forcing CPU.

The automatic compiler lowering selects the native graph entry on Windows
x64. It requires this package and a compatible compiler. There is no
automatic conversion of arbitrary loops or third-party model formats.
A dense plan with at least 33,554,432 multiply-adds and a widest layer
of at least 4,096 batch outputs starts probing on call 8. Inspect
`dense_route(net)` for the current execution path. Pass `.Gpu` as the
last argument to require hardware or `.Cpu` to keep execution on CPU.

### CPU inference memory

The CPU path and the CPU side of automatic selection compute each
hidden dot product in signed 32-bit arithmetic. The same worker adds
the optional bias, applies ReLU and the shift, then clamps to 127 before
storing one byte. Final scores stay signed 32-bit and go directly into
the caller's output.

Dense plans alternate between two buffers, each sized for the widest
hidden layer that writes to it. For 1,000 images and widths
784 → 256 → 128 → 10, the hidden workspace falls from 1,536,000 to
384,000 bytes. A single affine layer needs no hidden workspace. The
two-layer MLP retains one byte per hidden value, down from five.
For one input with at most 256 hidden values, it also uses a temporary
1 KiB stack array for a separate activation pass. These counts exclude
model parameters, inputs, outputs and GPU comparison storage.

### Host measurements after fusion

Warm CPU time in milliseconds per 1,000 images on one shared Windows
x64 PC. Each cell is the median of eight fresh processes ± sample
standard deviation. The order rotated each round. Each process ran
400 batches, timing the last 150, with 16 workers and release level 3.

| Model | Previous host path | Fused host path | Fused path on upstream Blood |
|---|---:|---:|---:|
| MNIST | 1.006 ± 0.033 | 0.862 ± 0.030 | 1.284 ± 0.032 |
| Fashion-MNIST | 1.008 ± 0.038 | 0.858 ± 0.011 | 1.273 ± 0.040 |

The first two columns use the same RabbitBlood Preview 31 compiler.
Whole-process medians fell from 422 to 367 ms and from 422 to 363 ms,
respectively. The third column runs the same portable arithmetic on
[Blood v0.0.29](https://github.com/anomalyco/blood/tree/e81cbcb1b714fe58b5f7105029795fb684385674)
without the Windows plan API. All 200,000 scores matched an independent
64-bit reference. The two-layer MLP showed little change on a single
input. These results cover the CPU only.

### Startup and validation

The automatic path starts one background worker with a private one-element
fixture. It opens Direct3D and runs both activation and projection while
predictions continue on CPU. A failed probe keeps execution on CPU.
The optional `prewarm()` starts or polls that same worker and returns
false while pending. Device creation still takes time. Explicit GPU calls,
resource cleanup and other native operations can wait for the device lock.
Use `trim()` when idle to discard cached state and permit a fresh probe.

On a GeForce RTX 4070 SUPER, the median slowest call in a 384-call test
of the two-layer digit model below fell from 230.6 to 2.9 ms. Median
whole-process time fell from 410 to 373 ms across six paired runs.
The change overlaps startup with CPU work. An explicit cold GPU request
still took about 230 ms on the following three-layer models.

| Classifier | Upstream CPU | RabbitBlood CPU | Resident GPU | Auto | INT8 accuracy |
|---|---:|---:|---:|---:|---:|
| [MNIST](https://www.tensorflow.org/datasets/catalog/mnist) | 2.446 ms | 1.556 ms | 0.218 ms | 0.217 ms | 98.34% |
| [Fashion-MNIST](https://github.com/zalandoresearch/fashion-mnist) | 2.511 ms | 1.591 ms | 0.217 ms | 0.221 ms | 89.30% |

Warm medians per 1,000 images, five rotated processes per path, 400
calls per process with the final 150 timed for this table. Compiled at
release level 3 with four workers. [Upstream Blood](https://github.com/anomalyco/blood/tree/72579602c80ae5f85b8baca9ab1403e4ec05ec10)
ran the same CPU kernel. Each 784 → 256 → 128 → 10 network was trained
on CPU and quantized with hidden shifts 11 and 8. The original FP32
models scored 98.35% and 89.25% respectively. Quantization changed 15
and 73 predictions. The CPU and GPU INT8 scores agreed exactly with an
independent INT64 implementation on both complete 10,000-image test sets.
These results apply to the tested models and hardware.

### Earlier Windows x64 measurements

On an NVIDIA GeForce RTX 4070 SUPER a 64 → 1,024 → 10 classifier scored
1,758 of 1,797 held-out [UCI handwritten digits](https://archive.ics.uci.edu/dataset/80/optical%2Brecognition%2Bof%2Bhandwritten%2B)
correctly. A fixed seed generated signed first-layer weights. The second
layer was fitted by ridge regression on the training split and quantized
to INT8. CPU and GPU scores agreed exactly with an independent INT64
reference. The same classifier with floating-point output weights
got the same number correct. This result is specific to the tested model.

| Path | Warm batch | Whole process, 384 batches |
|---|---:|---:|
| [Upstream Blood](https://github.com/anomalyco/blood/tree/c816a996a088017dea12f3ccbfe1c4534d9037bd) running the same CPU reference | 2.322 ms | 931 ms |
| RabbitBlood CPU | 1.751 ms | 681 ms |
| Two GPU projections with host activation | 1.170 ms | 712 ms |
| GPU with resident activation | 0.142 ms | 336 ms |
| Automatic | 0.154 ms | 451 ms |

Medians from six rotated process runs per mode after a discarded round,
release optimization level 3 with four workers. Warm timing excludes
the first 68 calls and includes transfers. Process timing includes data
loading, checksums, setup and shutdown. The machine was shared. For a
single digit CPU took 0.003 ms versus 0.047 ms on GPU. Auto chose CPU.
These figures measure this network and implementation, not general
language speed or LLM throughput.

## Run the hardware check

Use a Windows x64 native tools shell with Blood, Clang, LLD and the Windows SDK. From the workspace root, run the following commands with a new output directory.

```powershell
.\pkg\gpu\d3d11\Build-Smoke.ps1 -OutputDirectory .\gpu-out
.\gpu-out\RabbitBlood-GPU.exe
$LASTEXITCODE
```

The script links the C runtime statically. The executable needs Windows, a working graphics driver and hardware supporting [DirectCompute shader model 5](https://learn.microsoft.com/en-us/windows/win32/direct3d11/direct3d-11-advanced-stages-compute-shader). It uses the OS shader compiler and Direct3D runtime. There is no vendor SDK, CUDA, separate shader file or software rendering fallback. Exit zero verifies 58 hardware dispatches. The smoke program covers five vector lengths, five matrix shapes, four products with a captured right operand, 36 signed projections across nine tail sizes the maximum signed accumulation length and two two-layer inferences across a cache trim and a biased three-layer prediction. It checks all output values and guards the variable-length outputs with sentinels.

The regular `blood build gpu.d3d11.smoke.main --release` path uses the normal Windows runtime linkage. One-shot and prepared operations share one hardware device on the default adapter and cache up to four shaders. Native submissions are serialized. Closing a plan releases its own buffers. Call `gpu.d3d11.trim()` to drop cached references when idle. Live plans retain the references they need. Initial driver startup can take hundreds of milliseconds.
