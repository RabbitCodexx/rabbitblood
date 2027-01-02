# Windows x64 measurements

These measurements were collected on 1–2 January 2027 UTC. They describe one Windows PC and two trained INT8 networks. The compiler comparison uses the same applications and kernels on both sides. The NVIDIA support and stream policy come from RabbitBlood in both cases.

## Setup

- Ryzen 7 7700, 8 cores and 16 hardware threads, Windows build 26300, GeForce RTX 4070 SUPER, NVIDIA driver 617.42. Kernel images targeted compute capability 8.9 on this machine.
- RabbitBlood from this branch, based on [Blood 0.0.29](https://github.com/anomalyco/blood/commit/e81cbcb1b714fe58b5f7105029795fb684385674), compiler ID `1bb14b94`, 393 sealed standard-library source files.
- Upstream [Blood dev at 95b1925d](https://github.com/anomalyco/blood/commit/95b1925da470dace6dda9c4b5aac0155562b7ffc), version 0.0.30, compiler ID `9fbae295`, 399 sealed standard-library source files. Built with the 0.0.30 release compiler from the upstream bootstrap members.
- Release tools used LLVM 21.1.8. Upstream used Clang and the same generated Windows import libraries. RabbitBlood used its release kit. No Windows SDK, Visual Studio, CUDA Toolkit or Python inference library participated in building or running these applications. The external measurement harness used a high-resolution host timer and a separate NumPy int64 scoring oracle.
- Each timing cell shows **median ± sample standard deviation in milliseconds**, without removing slow samples. Order rotated and reversed. A cold compiler workspace has an empty local database and cache. The OS, filesystem and driver caches were not flushed. These are fresh processes on a running system.

## Compile, edit and rebuild

The [native runner](native-cuda/README.md) and prelinked kernel source were byte-identical across compilers. Each of 12 rounds started fresh for each of four build modes with 9 build jobs. We timed the compiler process through exit, repeated the same command, changed the error code for an empty header in `src/model.blood`, repeated the changed build, then restored the source. Validation ran after each timed build. All 240 binaries returned the expected code. Restoring the source restored the original native executable hash within each round.

| Compiler and flags | Fresh | Unchanged | Edit | Repeat edit state | Restore |
| --- | ---: | ---: | ---: | ---: | ---: |
| RabbitBlood `--native` | 648.63 ± 9.99 | 207.75 ± 8.50 | 251.53 ± 13.38 | 215.63 ± 6.45 | 245.55 ± 11.44 |
| Upstream `--dev` | 1486.71 ± 26.68 | 369.56 ± 10.29 | 471.51 ± 8.42 | 373.26 ± 11.05 | 404.30 ± 13.49 |
| RabbitBlood `--release --opt 3` | 1655.22 ± 19.04 | 219.87 ± 7.67 | 1193.29 ± 27.77 | 213.63 ± 7.52 | 252.50 ± 6.02 |
| Upstream `--release --opt 3` | 2086.55 ± 31.74 | 315.02 ± 7.26 | 1402.63 ± 25.36 | 325.35 ± 11.13 | 350.37 ± 14.10 |

Development flags select different backends. `--native` must produce a standalone x64 image, while the upstream Windows development build uses its normal compiler path. Release-to-release rows use the same optimization level. Each uses its own standard library and link path. The local environment reported shared-cache lease and automatic pruning warnings on some builds. Those runs used local object storage and are included.

## CUDA startup and direct inference

The [native executable](native-cuda/src) reads a model and ten 1,000-image frames over pipes. The timer starts before process creation. First batch ends when all 40,000 bytes of its scores arrive. Full time includes all input, 400,000 output bytes, cleanup and process exit. Packing and independent scoring take place outside timing. Each route had one untimed warmup and 16 timed fresh processes per dataset. Every returned byte and the driver's reported route were checked.

| Host and device image | MNIST first | MNIST full | Fashion first | Fashion full |
| --- | ---: | ---: | ---: | ---: |
| RabbitBlood native, local | 72.07 ± 5.15 | 103.19 ± 5.06 | 69.77 ± 6.34 | 98.96 ± 6.51 |
| RabbitBlood native, PTX | 117.74 ± 5.83 | 148.33 ± 5.91 | 116.99 ± 5.61 | 147.43 ± 5.74 |
| Upstream release, local | 74.58 ± 4.77 | 103.55 ± 4.62 | 76.23 ± 5.55 | 104.99 ± 5.74 |
| Upstream release, PTX | 115.79 ± 5.77 | 147.16 ± 5.67 | 114.23 ± 6.51 | 145.19 ± 6.72 |

Local prelinking moved device compilation to build time. The same improvement was visible with the upstream compiler. The native host needs only the sealed Blood compiler and generated source to build the final executable. The prelinked executable was 143,360 bytes and the portable version 116,224 bytes. Larger transfer buffers and a different host allocator gave inconsistent timing across datasets, so those variants were discarded.

## CPU versus automatic selection

The [release benchmark](cuda/bench/main.blood) runs with `--release --opt 3`, 16 threads and the same locally prelinked CUDA archive. On upstream 0.0.30 the task provider spelling changed from `std.tasks.PoolTasks` to `std.tasks.Tasks.Live`. That is the only benchmark source adaptation. Both programs read the same four files, prepare the same model snapshot, and compute top-1 counts and a checksum of every score. These timings include process launch and shutdown. This file-based benchmark and the direct pipe test above have different I/O and timing boundaries.

Each cell uses one warmup followed by 16 timed processes. A batch is 1,000 images. The long test cycles over the ten batches 40 times. First result time starts just before reading the model files. Warm time is the average prediction time across the last 150 of 400 batches, per run. GPU count is the median number of batches actually served by the GPU, including neither CPU predictions nor comparison trials.

| Dataset | Build and policy | 10 batches full | 400 batches full | First of 400 | Warm per batch | GPU count |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| MNIST | RabbitBlood cpu | 18.25 ± 2.46 | 328.25 ± 6.93 | 5.22 ± 0.14 | 0.7808 ± 0.0212 | 0 |
| MNIST | Upstream cpu | 22.85 ± 0.67 | 523.72 ± 7.84 | 5.68 ± 0.24 | 1.2710 ± 0.0196 | 0 |
| MNIST | RabbitBlood auto | 18.15 ± 0.40 | 167.46 ± 4.27 | 6.07 ± 0.18 | 0.1052 ± 0.0023 | 292.5 |
| MNIST | Upstream auto | 23.22 ± 2.47 | 173.76 ± 5.76 | 6.51 ± 0.22 | 0.1059 ± 0.0024 | 331 |
| Fashion | RabbitBlood cpu | 18.11 ± 2.48 | 330.05 ± 19.31 | 5.28 ± 0.28 | 0.7832 ± 0.0512 | 0 |
| Fashion | Upstream cpu | 23.06 ± 0.50 | 524.00 ± 17.18 | 5.71 ± 0.15 | 1.2683 ± 0.0305 | 0 |
| Fashion | RabbitBlood auto | 18.15 ± 0.61 | 166.85 ± 3.16 | 6.11 ± 0.17 | 0.1054 ± 0.0028 | 294 |
| Fashion | Upstream auto | 23.41 ± 0.87 | 174.19 ± 5.18 | 6.53 ± 0.18 | 0.1061 ± 0.0026 | 331 |

All short runs delivered CPU results. In a separate 16-round comparison, giving the scheduler a ten-batch estimate reduced RabbitBlood's median end-to-end time from 21.07 to 18.55 ms on MNIST and from 21.07 to 18.07 ms on Fashion-MNIST. In the long automatic runs, every process reported two Tensor Core layers, the prelinked image and a first CUDA result between batches 64 and 118. Warm GPU latency was very close across compilers. Faster CPU code also completed more work during GPU startup.

Every measured release loop reported zero additional Blood heap allocations and bytes in its counted window, starting at batch 1 for short runs and 251 for long runs. Those counters exclude setup, prior warmup, driver resources, native allocations and device memory. No allocation count was inferred for the standalone process. Separate verification runs checked every score on the long CPU and automatic routes. Unknown, low and maximum batch hints were also tested.

## Accuracy and inputs

The networks are independent trained dense classifiers with widths 784, 256, 128 and 10. Hidden layers apply ReLU with shifts 11 and 8, then clamp to 127. Each dataset uses 10,000 test images. A separate implementation with signed int64 accumulation recomputed every i32 score from the original untransposed weights. All 200,000 values matched. The stored floating-point model predictions differed slightly from the quantized predictions.

| Dataset | Float correct | INT8 correct | INT8 and float agree |
| --- | ---: | ---: | ---: |
| MNIST | 9,835 | 9,834 | 9,985 |
| Fashion-MNIST | 8,925 | 8,930 | 9,927 |

Supply your own data and weights. No weights, datasets, compiled GPU images or external compilers are published with these results.

| File | Binary layout |
| --- | --- |
| `weights.bin` | 234,752 signed i8 weights in layer, output, input order, followed by 394 signed little-endian i32 biases in layer and output order |
| `pixels.bin` | 10,000 × 784 signed i8 values in row order |
| `labels.bin` | 10,000 u8 class indices from 0 to 9 |
| `expect.bin` | 10,000 × 10 independent signed little-endian i32 scores |

SHA-256 identifiers for the recorded run follow. The wire input includes both weights and test frames. The compiled image can vary with the GPU and driver.

| Item | SHA-256 |
| --- | --- |
| RabbitBlood compiler | `79ef0d540301e6c63b38f3887ea3c47f53151b684e87d6b99fe64c18abfa42f5` |
| Upstream compiler | `3063ce5c1d0bf0c6dff648f7c81ea0ee6ca1de120ac8a297e3fe136b2e5b8426` |
| Generated prelinked source | `88cf56e68043d3510a4c12e533090c1b05506d649a73dec02f08a624484514e6` |
| Native local executable | `8b1df5fd36b80ff26ce88eedcb981e78b082929f82306fa2bdd32224759b5e99` |
| MNIST weights | `e4e382439784aabdc9b6e65714d88c331b607366ade13b227f5431a73e73dee3` |
| Fashion-MNIST weights | `43b4a1907bb0ce441e3dceeabb158e938913246894f09f3f688ee9b939ebc7b1` |
| MNIST wire input | `5912337d58890d655604d1c27f078958b1d481d4b90d49cb266eb14df3d0815e` |
| Fashion-MNIST wire input | `1adc6e61d7261e3d824902fd0d993006e600412ef3f8c30c87f368c09723f112` |
| MNIST expected scores | `fe8f5cab7e99a2d90cc808a616fbc6dba724cb5c8c2afa480582e14b61e2ea09` |
| Fashion-MNIST expected scores | `50012441ea6c5257aa8995f739e935607b1e222a1f4fdaa29c5412dd87ca8a8e` |

## Reproduce the checks

Start with the [native build](NATIVE.md) and [direct hardware checks](native-cuda/README.md). Use the [release kit](README.md) built with `--cuda-local` for the following commands, run from the repository root. Set `$modelDir` to one of the directories described above. Use a different database per workspace.

```powershell
blood check
blood test --release --timeout 180 compiler/dev_x64 compiler/asm compiler/drive/cli_parse_tests.blood compiler/emit/dev_x64_tests.blood compiler/emit/native_dev_tests.blood
Set-Location tools/windows-kit
blood test --release
Set-Location cuda
blood test --release
blood build gpu.cuda.smoke.main --release -o "$out/smoke.exe"
& "$out/smoke.exe"
blood build gpu.cuda.bench.main --release --opt 3 -o "$out/bench.exe"
$env:BLOOD_THREADS = "16"
& "$out/bench.exe" cpu $modelDir 400 verify
& "$out/bench.exe" auto $modelDir 400 verify
& "$out/bench.exe" auto $modelDir 10 time
& "$out/bench.exe" auto $modelDir 400 time
```

The benchmark prints checksum, correct predictions, setup ns, first result ns, worst prediction ns, total prediction ns, warm prediction sum ns, first GPU batch, first GPU result ns, Blood allocation count, Blood heap bytes, GPU batches, Tensor Core layers and local-image flag. Batch indices start at 1, with 0 meaning no GPU result. An automatic run of 300 or more batches fails if it never delivered a GPU result or did not finish on CUDA. An optional fifth argument on `auto` overrides the estimated number of batches.

## Validation scope

The compiler selection above reported 514 passes, 0 failures and 52 skips on Windows. The Windows kit reported 5 passes and the CUDA package reported 10. The four standalone runner variants passed 60 hardware checks each, including malformed input, truncated frames, shape limits, signed inputs and randomized comparisons. The build also passed `blood check`. Repository-wide lint exited 1. All 481 warnings and 22,262 advice messages were present on the starting tree at `e07848a7` after normalizing source positions.

A separate local suite compared 148 programs against the upstream compiler. It checked build status, exit status, standard output and the category of a rejection or trap where available. These included eight expected compilation errors and eight runtime traps. Strict native builds matched 146 cases. Two valid programs that use full standard I/O were refused. Development mode with `BLOOD_DEV_BACKEND=x64` and the release toolchain available matched all 148, using LLVM for those two programs. Diagnostics differ in detail. The local suites and the measurements cover a subset of the language and one GPU.
