# Direct CUDA for RabbitBlood on Windows x64

This package sends signed INT8 dense networks to the NVIDIA driver using
RabbitBlood's own kernels. There is no Direct3D, CUDA Toolkit, CUDA runtime
library, NVRTC, cuBLAS or Python dependency. The driver must supply
`nvcuda.dll` in System32. Windows system APIs and the OS C runtime are still
used. The compiler kit uses LLVM. The result is a native Windows program.

For a standalone host compiled without LLVM or a C bridge, use the
[native CUDA runner](../native-cuda/README.md). This page describes the
release package, which additionally offers a CPU implementation.

## Use a prepared kit

With this folder as the working directory and the prepared `blood.exe` on PATH,
run `blood test --release` for device-independent checks. Run
`blood build gpu.cuda.smoke.main --release -o smoke.exe` and then
`.\smoke.exe` to check an installed card. A nonzero exit means failure,
including a missing card. No CPU fallback can turn this into a pass.

To use the package elsewhere, copy `package.blood` and `src/` together into a
workspace member. Use the dependency from [the sample](smoke/package.blood).
The FFI permission gives native code the privileges of the application.

```blood
namespace demo

pub fn main() -> u8 {
    provide { gpu.cuda.Driver } {
        defer { gpu.cuda.trim() }
        let plan = gpu.cuda.prepare_dense(
            1, [2u32, 1u32], [], [3i8, -2i8], [7i32], .Latency,
        ) ?? return 1
        defer { gpu.cuda.close_dense(move plan) }
        let scores = [0i32; 1]
        gpu.cuda.predict(plan, [4i8, 1i8], mut scores) ?? return 2
        if scores[0] == 17 { 0 } else { 3 }
    }
}
```

## Choose a policy

- `.Latency` uses signed dp4a throughout. Choose this for short GPU sessions.
- `.Throughput` is the default. Layers with at least 32 rows, 32 outputs and
  16,777,216 products can use Tensor Cores on compute capability 8.0 and
  later. The kit embeds sm_80 and sm_89 PTX. If the driver rejects the fast
  module, those layers use dp4a. Use `tensor_layers(plan)` to inspect the count.
  A driver error during prediction is returned to the caller.
- `prewarm()` starts a background probe for both kernels. Skip it when
  minimizing startup for a short run. Keep the plan alive across predictions.
  Up to 16 plans share one device and one serialized stream. `trim()` releases
  idle device state or defers release until the last plan closes.

The driver must support compute capability 6.1 or higher for dp4a. Only the
first device is used. Model loading and quantization are the caller's job.

## Automatic CPU and GPU selection

Call `gpu.cuda.prepare_stream(m, dims, shifts, weights, bias, expected_batches)`
inside a scope providing `gpu.cuda.Driver` and a task scheduler. The optional
last argument defaults to zero for an unknown stream length. Call
`gpu.cuda.predict_stream(mut stream, frame, mut scores)` once per frame and
always close the stream with `gpu.cuda.close_stream(move stream)`.
The returned `Route` identifies the source of the delivered scores.

Small graphs stay on CPU. Known bursts of at most four batches or fewer
than 2³² total multiply-adds defer startup. If a short stream exceeds its
estimate, it becomes eligible on the next valid batch. Larger workloads
prime the driver while serving CPU results. The first four device results
must match every CPU score. At least two of the last three timed comparisons
must save more than one eighth of CPU time. The stream keeps its host
snapshot and recomputes a failed GPU request on CPU.

`stream_stage` reports the decision. `stream_kernels` returns the active
Tensor Core layer count and whether the local image was used.
`prepare_host` uses the same validation and reusable buffers without probing
the driver. See [the benchmark program](bench/main.blood) and
[the measurements](../BENCHMARKS.md) for an end-to-end example. Selection
applies to this API. It does not transform arbitrary Blood loops into GPU kernels.

## Data contract

Provide a batch size, two to nine positive widths, and one right shift from
0 to 30 per hidden layer. Concatenate signed byte weights by layer, then
output channel, then input channel. Biases are signed 32-bit integers in
output-channel order. For input width k, each bias magnitude must be at
most 2147483647 − 16384k. Input width is limited to 131071 per layer.
The entire graph allows 16,777,216 weights, 1,048,560 bias values and
536,870,912 multiply-adds per batch. Each matrix holds at most 16,777,216
elements. Batch size and each output width are at most 1,048,560.

The plan snapshots parameters on the GPU. Hidden outputs are
`min(127, max(0, dot + bias) >> shift)`. Final scores are signed i32.
Input and output are row-major slices with exact lengths. Use independent
storage. Scores are copied to the caller only on successful readback.

## Credits

[Blood](https://github.com/anomalyco/blood) is by Anomaly and its contributors.
RabbitBlood is a fork. Neon wrote the [Blood PTX generator](../../../pkg/gpu/ptx)
and its kernels. The typed design follows
[mozayed007/BML](https://github.com/mozayed007/BML) (MIT). The driver bridge
shares RabbitBlood's [NVIDIA backend](../../../pkg/gpu/nvidia).
