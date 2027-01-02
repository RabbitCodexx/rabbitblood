# Direct CUDA from a native Blood executable

The [runner](src/model.blood) evaluates one to eight signed INT8 dense layers. The host program, Windows calls, model validation and GPU dispatch are written in Blood. It uses the NVIDIA CUDA Driver API in the installed System32 driver. It requires a compatible NVIDIA GPU and driver. No CUDA Toolkit, CUDA runtime library, cuBLAS, Python, C shim or Direct3D is used to build or run the native application with the prepared tools.

## Build and check

Follow the [native kit guide](../NATIVE.md) to set `$root` and `$out` and prepare the compiler and helpers. From the repository root, generate trusted PTX and build in a fresh copy of this package.

```powershell
& "$out/emit.exe" "$out/ptx"
Copy-Item "$root/tools/windows-kit/native-cuda" "$out/app" -Recurse
& "$out/kit.exe" --native-cuda-local "$out/ptx" "$out/app/src"
Set-Location "$out/app"
& "$out/blood.exe" build rabbit.infer.main --native -o "$out/infer.exe"
& "$out/check-native.exe" "$out/infer.exe" local
```

Check each exit status. Use `--native-cuda` and the checker's `ptx` argument for a portable build without device linking. The portable generator can run without an NVIDIA card. The inference and hardware checks always need a real card. The local generator calls the driver linker and checks the resulting code and function names before emitting `src/kernels.blood`. Use private, fresh build folders. Input PTX is executable device code. The initial format checks cannot establish its origin. Keep generated images and model data out of source control.

The local program tries the embedded image only on the same compute capability. It retries with PTX when the architecture differs or the driver rejects the image. Computation needs capability 6.1 or newer. Eligible layers use Tensor Cores on 8.0 or newer. The runner uses device zero and reports `cuda local` or `cuda ptx` on stderr, plus `tensor` when that kernel is available for this request. A CUDA error does not produce a CPU result.

## Test a trained model

With the model files described in the [benchmark record](../BENCHMARKS.md), run the following command.

```powershell
& "$out/check-native.exe" "$out/infer.exe" local "$modelDir"
```

The [controller](../check/model.blood) converts an output-major 784 → 256 → 128 → 10 network to the wire format below. It sends ten batches to a single process, reads each reply before writing the next batch, compares all 100,000 signed scores to independent expected bytes and reports top-1 accuracy. It checks child exit, route and EOF. No model files or training data ship in this repository update.

## RBN1 binary protocol

One process accepts one model and a declared number of input frames. All multibyte fields are little-endian. Use binary pipes. Read each reply before sending the next frame to avoid filling both pipes. Reuse a process to keep weights and two alternating activation buffers on the GPU.

| Byte offset | Type | Field |
| ---: | --- | --- |
| 0 | 4 bytes | ASCII `RBN1` |
| 4 | u32 | Rows per frame, 1 to 1,048,560 |
| 8 | u32 | Number of frames, 1 to 1,000,000 |
| 12 | u32 | Depth, 1 to 8 |
| 16 | 9 × u32 | Input width followed by each output width. Unused slots are zero. |
| 52 | 7 × u32 | Right shifts for hidden layers, 0 to 30. Unused slots are zero. |

For each layer with input width `k` and output width `n`, send the following two blocks.

1. Pack signed i8 weights as `[ceil(k/4)][n][4]`. Each four-byte group contains consecutive input weights for the same output channel. Zero-fill the last word.
2. Append `n` signed i32 biases in output-channel order. Each magnitude is bounded by `2147483647 − 16384 × k`. This keeps all signed accumulations in range.

For every frame, write `rows` row-major inputs of signed i8 values with each row zero-padded to a multiple of four bytes. Hidden values are `min(127, max(0, dot + bias) >> shift)`. The final output on stdout is exactly `rows × final_width` signed i32 scores in row-major order. There is no output header. The runner consumes the declared frames and exits without waiting for more input.

Each input width is at most 131,071. Each frame matrix and the total weight count are bounded by 16,777,216 logical elements. Total bias count is at most 1,048,560. One frame may require at most 536,870,912 multiply-adds. Shape limits are checked before starting CUDA. The device memory block is allocated once. The 128 KiB host transfer buffer supports partial reads and writes.

A zero exit means all declared frames completed. Codes 2–3 reject the header and shape. Codes 10–19 cover the driver, device, module and launch-argument setup. Codes 20–26 cover allocation, weight upload, bias upload, input, dispatch, readback and output, respectively. A later failure can leave earlier frames or a partial reply on stdout. Check both byte counts and exit status before accepting a run.

For CPU fallback with runtime score comparison, use the separate [release stream API](../cuda/README.md).
