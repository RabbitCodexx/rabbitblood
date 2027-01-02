# Windows x64 measurements

These measurements were collected on 2 January 2027 UTC. They describe one Windows PC and two trained INT8 networks. The compiler comparison uses the same applications and kernels on both sides. The NVIDIA support and stream policy come from RabbitBlood in both cases. See the [first run against Blood 0.0.30](https://github.com/RabbitCodexx/rabbitblood/blob/a76509756f1730d42c457ef720f86232ee736a6a/tools/windows-kit/BENCHMARKS.md) for the earlier comparison.

## Setup

- Ryzen 7 7700, 8 cores and 16 hardware threads, Windows build 26300, GeForce RTX 4070 SUPER, NVIDIA driver 617.42. Kernel images targeted compute capability 8.9 on this machine.
- RabbitBlood [at a712b9b5](https://github.com/RabbitCodexx/rabbitblood/commit/a712b9b5aa3362bc15e6aa5aa8c092e74645c90c), based on [Blood 0.0.29](https://github.com/anomalyco/blood/commit/e81cbcb1b714fe58b5f7105029795fb684385674), compiler ID `fff6af95`, 393 sealed standard-library source files.
- Upstream [Blood dev at b426a4b4](https://github.com/anomalyco/blood/commit/b426a4b4f4a2b47c4db4eb99124a1a788d8250df), version 2027.1.1, compiler ID `bdb7ce0e`, 399 sealed standard-library source files. Built with the 0.0.30 release compiler from the upstream bootstrap members.
- Release tools used LLVM 21.1.8. Upstream used Clang and the same generated Windows import libraries. RabbitBlood used its release kit. No Windows SDK, Visual Studio, CUDA Toolkit or Python inference library participated in building or running these applications. The external measurement harness used a high-resolution host timer and a separate NumPy int64 scoring oracle.
- Each timing cell shows **median ± sample standard deviation in milliseconds**, without removing slow samples. Order rotated and reversed. A cold compiler workspace has an empty local database and cache. The OS, filesystem and driver caches were not flushed. These are fresh processes on a running system.

## Compile, edit and rebuild

The [native runner](native-cuda/README.md) and prelinked kernel source were byte-identical across compilers. Each of 12 rounds started fresh for each of four build modes with 9 build jobs. We timed the compiler process through exit, repeated the same command, changed the error code for an empty header in `src/model.blood`, repeated the changed build, then restored the source. Validation ran after each timed build. All 240 binaries returned the expected code. Restoring the source restored the original native executable hash within each round.

| Compiler and flags | Fresh | Unchanged | Edit | Repeat edit state | Restore |
| --- | ---: | ---: | ---: | ---: | ---: |
| RabbitBlood `--native` | 655.94 ± 17.12 | 208.89 ± 10.06 | 253.44 ± 9.41 | 208.32 ± 11.69 | 249.95 ± 18.40 |
| Upstream `--dev` | 1476.43 ± 35.19 | 359.74 ± 11.00 | 491.60 ± 21.84 | 378.94 ± 14.74 | 400.31 ± 11.61 |
| RabbitBlood `--release --opt 3` | 1654.19 ± 35.09 | 217.65 ± 6.62 | 1186.58 ± 15.77 | 211.86 ± 28.06 | 252.78 ± 5.75 |
| Upstream `--release --opt 3` | 2070.85 ± 110.41 | 317.05 ± 12.41 | 1405.55 ± 28.64 | 323.21 ± 10.76 | 353.48 ± 8.58 |

RabbitBlood finished first in all 12 paired rounds for fresh builds, unchanged builds and edits in both comparisons. Development flags select different backends. `--native` must produce a standalone x64 image, while the upstream Windows development build uses its normal compiler path. Release-to-release rows use the same optimization level. Each uses its own standard library and link path. The local environment reported shared-cache lease warnings on 180 of 240 builds and occasionally skipped automatic pruning. Those runs used local object storage and are included.

## CUDA startup and direct inference

The [native executable](native-cuda/src) reads a model and ten 1,000-image frames over pipes. The timer starts before process creation. First batch ends when all 40,000 bytes of its scores arrive. Full time includes all input, 400,000 output bytes, cleanup and process exit. Packing and independent scoring take place outside timing. Each route had one untimed warmup and 16 timed fresh processes per dataset. Every returned byte and the driver's reported route were checked. The hosts were built with RabbitBlood `--native` and upstream `--release --opt 3` respectively.

| Host and device image | MNIST first | MNIST full | Fashion first | Fashion full |
| --- | ---: | ---: | ---: | ---: |
| RabbitBlood native, local | 68.15 ± 3.93 | 97.33 ± 4.33 | 67.53 ± 1.42 | 96.41 ± 1.67 |
| RabbitBlood native, PTX | 108.64 ± 2.25 | 138.90 ± 3.12 | 110.67 ± 3.59 | 140.76 ± 3.88 |
| Upstream release, local | 68.20 ± 4.58 | 97.48 ± 4.64 | 67.32 ± 3.35 | 96.29 ± 3.48 |
| Upstream release, PTX | 110.71 ± 4.97 | 141.07 ± 4.70 | 110.32 ± 2.85 | 140.80 ± 4.11 |

Local prelinking moved device compilation to build time. It reduced first-batch time in all 16 paired rounds per dataset. The same improvement was visible with the upstream compiler. Full prelinked inference was effectively tied across compilers. RabbitBlood finished first in 8 of 16 MNIST pairs and 9 of 16 Fashion-MNIST pairs. The native host needs only the sealed Blood compiler and generated source to build the final executable. The prelinked executable was 143,360 bytes and the portable version 116,224 bytes. Larger transfer buffers and a different host allocator gave inconsistent timing across datasets, so those variants were discarded.

## CPU versus automatic selection

The [release benchmark](cuda/bench/main.blood) runs with `--release --opt 3`, 16 threads and the same locally prelinked CUDA archive. On the upstream build the task provider spelling changed from `std.tasks.PoolTasks` to `std.tasks.Tasks.Live`. That is the only benchmark source adaptation. Both programs read the same four files, prepare the same model snapshot, and compute top-1 counts and a checksum of every score. These timings include process launch and shutdown. This file-based benchmark and the direct pipe test above have different I/O and timing boundaries.

Each cell uses one warmup followed by 16 timed processes. A batch is 1,000 images. The long test cycles over the ten batches 40 times. First result time starts just before reading the model files. Warm time is the average prediction time across the last 150 of 400 batches, per run. GPU count is the median number of batches actually served by the GPU, including neither CPU predictions nor comparison trials.

| Dataset | Build and policy | 10 batches full | 400 batches full | First of 400 | Warm per batch | GPU count |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| MNIST | RabbitBlood cpu | 17.83 ± 0.73 | 323.38 ± 6.27 | 5.03 ± 0.09 | 0.7646 ± 0.0214 | 0 |
| MNIST | Upstream cpu | 23.00 ± 2.95 | 517.76 ± 20.26 | 5.58 ± 0.15 | 1.2548 ± 0.0544 | 0 |
| MNIST | RabbitBlood auto | 18.13 ± 2.70 | 165.46 ± 4.43 | 5.92 ± 0.15 | 0.1049 ± 0.0022 | 294 |
| MNIST | Upstream auto | 23.04 ± 3.07 | 169.70 ± 2.85 | 6.39 ± 0.12 | 0.1061 ± 0.0022 | 333 |
| Fashion | RabbitBlood cpu | 18.00 ± 2.74 | 324.44 ± 5.31 | 5.04 ± 0.07 | 0.7640 ± 0.0176 | 0 |
| Fashion | Upstream cpu | 22.82 ± 3.35 | 518.72 ± 9.27 | 5.53 ± 0.15 | 1.2573 ± 0.0395 | 0 |
| Fashion | RabbitBlood auto | 17.79 ± 0.65 | 165.15 ± 5.21 | 5.92 ± 0.16 | 0.1043 ± 0.0031 | 294 |
| Fashion | Upstream auto | 22.91 ± 0.89 | 169.43 ± 3.48 | 6.42 ± 0.12 | 0.1045 ± 0.0030 | 333 |

All short runs delivered CPU results. In the long automatic runs, every process reported two Tensor Core layers, the prelinked image and a first CUDA result between batches 63 and 116. The first GPU batch depends on CPU throughput during driver startup. The earlier ten-batch scheduling experiment is in the first run linked above.

Automatic selection took less time than RabbitBlood CPU execution in all 16 paired long runs per dataset. Against upstream using the same automatic policy, RabbitBlood finished first in 14 of 16 MNIST pairs and 12 of 16 Fashion-MNIST pairs. The small median difference between compilers overlaps the run-to-run variation. The ten-batch test showed no consistent benefit from automatic selection over CPU mode.

Every measured release loop reported zero additional Blood heap allocations and bytes in its counted window, starting at batch 1 for short runs and 251 for long runs. Those counters exclude setup, prior warmup, driver resources, native allocations and device memory. No allocation count was inferred for the standalone process. Separate verification runs checked every score on the long CPU and automatic routes. Separate tests exercised unknown, low and maximum batch hints.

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
| RabbitBlood compiler | `d791170f62155246e6e2e02214197659b3d2cbd3aa566c9b1aaf71aff4d5e22e` |
| Upstream compiler | `717857893b47f41e7533aadd49af75037f91e500fa603a62d57dd34888d80604` |
| Generated prelinked source | `88cf56e68043d3510a4c12e533090c1b05506d649a73dec02f08a624484514e6` |
| Native local executable | `8b1df5fd36b80ff26ce88eedcb981e78b082929f82306fa2bdd32224759b5e99` |
| Native PTX executable | `fea45eb6bee8d3036b5a440977fbb9ff86b72843d4b31712a3d5805d4d90860c` |
| Upstream local executable | `0d6bafa164344c42418c06047fd524ec6ad554c4f814fe478969f6fffe5a0287` |
| Upstream PTX executable | `624c5bcbb66b6d4bcba7aa44a9e770bb61e9cd7d8cfc8af4b11460de828920b3` |
| RabbitBlood stream executable | `875d5cbcae11f3d124b3372c81acf19fdcb68dae42bf66d6a7bc76172fa426c8` |
| Upstream stream executable | `f2a954fece288a5dedef2c3642a4b4cf8e8cc813dde3b8958a168b542c109520` |
| MNIST weights | `e4e382439784aabdc9b6e65714d88c331b607366ade13b227f5431a73e73dee3` |
| Fashion-MNIST weights | `43b4a1907bb0ce441e3dceeabb158e938913246894f09f3f688ee9b939ebc7b1` |
| MNIST wire input | `5912337d58890d655604d1c27f078958b1d481d4b90d49cb266eb14df3d0815e` |
| Fashion-MNIST wire input | `1adc6e61d7261e3d824902fd0d993006e600412ef3f8c30c87f368c09723f112` |
| MNIST expected scores | `fe8f5cab7e99a2d90cc808a616fbc6dba724cb5c8c2afa480582e14b61e2ea09` |
| Fashion-MNIST expected scores | `50012441ea6c5257aa8995f739e935607b1e222a1f4fdaa29c5412dd87ca8a8e` |

## Reproduce the checks

Start with the [native build](NATIVE.md) and [direct hardware checks](native-cuda/README.md). Use the [release kit](README.md) built with `--cuda-local` for the following commands, run from the repository root. Set `$modelDir` to one of the directories described above. Use a different database per workspace. Set `TEMP`, `TMP` and `TMPDIR` to a writable path without `!`, `%` or quotes. The Windows symlink test rejects paths that would be unsafe in its shell command.

```powershell
blood check
blood test --release --timeout 180 compiler/dev_x64 compiler/asm compiler/drive/cli_parse_tests.blood compiler/emit/dev_x64_tests.blood compiler/emit/native_dev_tests.blood compiler/drive/build/targets_tests.blood compiler/drive_core/link_policy_tests.blood compiler/llvm/llvm_p0_tls_cone_tests.blood compiler/drive_core/toolchain/link_flags_tests.blood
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

The compiler selection above reported 636 passes, 0 failures and 52 skips on Windows. The Windows kit reported 5 passes and the CUDA package reported 10. The four standalone runner variants passed 60 hardware checks each, including malformed input, truncated frames, shape limits, signed inputs and randomized comparisons. The build also passed `blood check`. Repository-wide lint exited 1. All 481 warnings and 22,262 advice messages were present on the starting tree at `e07848a7` after normalizing source positions. The changed-file lint check also reported zero new findings across 48 source files.

A separate local suite compared 148 programs against both pinned upstream compilers. It checked build status, exit status, standard output and the category of a rejection or trap where available. These included eight expected compilation errors and eight runtime traps. Strict native builds matched 146 cases. Two valid programs that use full standard I/O were refused. Development mode with `BLOOD_DEV_BACKEND=x64` and the release toolchain available matched all 148, using LLVM for those two programs. Diagnostics differ in detail. The local suites and the measurements cover a subset of the language and one GPU. The 52 skips include tests that require POSIX process support or other host operating systems.

Windows integration tests exercised 80 host and plugin launches across development, release, optimization level 3 and ThinLTO builds. Each of the four plugins also refused to load into a process without the host interface. A separate C-compatible DLL test passed 128 cycles of successful calls, overflow traps and recovery. The compiler refused five invalid output names in each of six command modes, a reserved header path and 14 incompatible native flag combinations. After the linker fixes, repeated builds also worked where Windows denied hard links. Failure tests covered late header errors and read-only or locked destinations. All three output hashes (library, header and import library) survived each of the four file protection tests.
