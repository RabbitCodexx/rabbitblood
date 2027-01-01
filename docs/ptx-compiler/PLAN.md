# PTX compiler plan

Status: design chosen. PTX codegen is starting now. The CUDA C++ port is
already in progress.

Blood is by [Anomaly](https://github.com/anomalyco/blood) and its contributors
(MIT). RabbitBlood is an independent fork. This plan covers compiling a
RabbitBlood GPU kernel to NVIDIA PTX for the existing direct driver path in
[`pkg/gpu/nvidia`](../../pkg/gpu/nvidia).

RabbitBlood is meant to replace the CUDA toolkit, not work around it. PTX
through the driver is the current NVIDIA route, not the endpoint. The
priority target is Windows x64 on a consumer NVIDIA card, the RTX 4070
SUPER (`sm_89`). ARM64 is out of scope. Finish fast inference first.

## Chosen design

Compile a closed kernel subset of Blood to PTX text. Do not lower full BIR,
and do not add an LLVM NVPTX backend.

Today the MNIST kernel is a hand-written PTX string in
[`pkg/gpu/nvidia/direct.c`](../../pkg/gpu/nvidia/direct.c). The C host loads
`nvcuda.dll` from System32, resolves CUDA driver entry points by name, and
passes that string to `cuModuleLoadData`. The build links no NVIDIA header,
import library, or toolkit file. The driver JITs the PTX for the installed
card.

BIR is the host IR. [`BirOp`](../../compiler/bir/bir_ops_gen.blood) includes
heap buffers, strings, services, FFI, traps, and runtime calls. A GPU kernel
cannot use those. Lowering all of BIR would be a second host backend. LLVM
already emits host code ([`compiler/llvm`](../../compiler/llvm)); an NVPTX
path would pull GPU address spaces into that emitter and still produce PTX
text that this host already knows how to load. The MNIST kernel needs thread
indices, global loads and stores, a counted loop, integer arithmetic, and
`dp4a`. A subset checker plus a direct PTX printer is the smallest design
that can compile that kernel and be tested on a machine with no GPU.

Host Blood stays on the current LLVM path. A `@kernel` function is compiled
only through the kernel IR. The first backend prints PTX. The surface
language stays backend-independent, so another backend can consume the same
IR later. A `@kernel` function is not emitted into the host module, and
host Blood cannot call it as an ordinary function.

Codegen is structured so an existing pure-RabbitBlood PTX prototype from
31 Dec, kept outside this repo, can be merged or compared later. That
prototype is described only as `sm_61` kernels plus Ada Tensor Core INT8
and FP8 kernels. This plan does not invent its contents, and this pass
does not duplicate it. Tensor Core kernels are not implemented in this
pass. Any future Tensor Core path keeps the generic `dp4a` fallback.

## Facts the kernel must keep

These come from the current host and kernel. Later threads keep them.

- Signed INT8 dense layers. The MNIST net is 784 → 256 → 128 → 10.
- One thread owns one output neuron of one image (`channel`, `row`).
- Four signed bytes share one 32-bit word, so one `dp4a.s32.s32` does four
  multiply-adds. Input rows are padded to a word with zeros. A partial
  weight word is zero-padded the same way.
- Weight word `p` of neuron `j` sits at `w[p * neurons + j]`, so neighboring
  threads read neighboring words. The host pack in `direct.c` writes that
  layout from row-major `H × K` weights.
- A batch is 1,000 images. The host copies the packed input up from
  page-locked memory (`cuMemAllocHost_v2`), launches once per layer, then
  copies 10,000 INT32 scores back.
- Hidden layers apply ReLU, a right shift, and saturation at 127, then store
  `u8` with the row stride rounded up to a multiple of 4. The last layer
  stores INT32 scores and applies no activation.
- Launch geometry stays 32 channels by 16 rows per block. Entry name stays
  `dense`. Parameter order stays `x`, `w`, `bias`, `dst`, `rows`, `words`,
  `cols`, `shift`, `last`.
- PTX ISA 5.0, `.target sm_61`, 64-bit addresses. Cards below compute
  capability 6.1 stay rejected. The priority comparison GPU is the RTX
  4070 SUPER (`sm_89`) on Windows x64.
- One to eight layers, the existing size limits, and the INT32 partial-sum
  bound stay as [`pkg/gpu/nvidia/README.md`](../../pkg/gpu/nvidia/README.md)
  and `direct.c` already state them.

## Kernel subset and IR contract

Thread 1 implements this contract. Thread 2 writes the MNIST kernel against
it.

### Marking and signature

- A kernel is a top-level `fn` marked `@kernel`. The attribute and the
  kernel subset carry no PTX names, registers, or address spaces. Resolve
  today refuses unknown attributes on a `fn`
  ([`refuse_fn_attr`](../../compiler/resolve/items_more.blood)). Thread 1
  adds `@kernel` to that allowed set. `compiler/` and `std/` must still
  build with the seed in `.github/release/seed.json`, so those trees do
  not use `@kernel` until the seed is bumped. Kernel source lives under
  `pkg/`.
- The function returns `()`. It has no `needs`, no `fails`, and no generics.
- Parameters are only `u32`, `i32`, `[u32]`, `[i32]`, `[u8]`, `mut [u32]`,
  `mut [i32]`, or `mut [u8]`. Each slice becomes one 64-bit device pointer
  parameter. Slice lengths are not kernel parameters. The kernel uses the
  scalar parameters, matching the current launch, which does not pass slice
  lengths.
- The MNIST entry is named `dense` and keeps the nine parameters above, in
  that order. `x` and `w` are `[u32]`. `bias` is `[i32]`. `dst` is `mut [u8]`.
  The last layer stores INT32 scores with a word store at byte index
  `(row * cols + channel) * 4`. A hidden layer stores `u8` at
  `row * ((cols + 3) & ~3) + channel`.

### Allowed Blood

- Locals of type `u32`, `i32`, `u8`, or `bool`.
- `if` / `else`, `return`, and `for i in 0..n` or `for i in 0..=n` where the
  bound is a `u32` local or parameter.
- Wrapping 32-bit `+`, `-`, `*`, `&`, `|`, `^`, `<<`, `>>`, and unary `~`.
  Comparisons. `std.num.min` and `std.num.max` on `i32` or `u32`. The MNIST
  hidden-row stride uses `& ~3`.
- Index load from a slice parameter. Index store to a `mut` slice parameter.
  Indices are `u32`. A `u32` load requires a 4-byte-aligned index when the
  slice element is `u8`.
- Calls only to the builtins below. No other calls, including other Blood
  functions.

Kernel integer arithmetic wraps at 32 bits, matching the current PTX
(`add.u32`, `mul.lo.u32`, `mad.lo.u32`). The host still rejects a network
whose partial sums could leave INT32 before launch.

### Builtins

These names are legal only inside a `@kernel` body. Each returns `u32`
unless noted. Thread 1 recognizes the calls; a host call to the same name
is refused.

- `gpu.kernel.thread_x`, `thread_y`, `block_dim_x`, `block_dim_y`,
  `block_x`, `block_y`
- `gpu.kernel.dot4_i8(a: u32, b: u32, acc: i32) -> i32` — four signed
  bytes in each word, little-endian, accumulate into `i32`. The NVIDIA
  printer lowers this to `dp4a.s32.s32`.

These names are backend-neutral. The surface language does not use PTX
register or special-register names.

Thread identity in the MNIST kernel is:

```text
channel = block_x * block_dim_x + thread_x
row     = block_y * block_dim_y + thread_y
```

A thread whose `channel >= cols` or `row >= rows` returns without writing.

### Refused

Heap values (`Vec`, `buf`, `str`, `Box`), floats, services, FFI, allocation,
recursion, `match` on enums, closures, and any BIR op outside the list
below. The checker walks the kernel's [`BirFunction`](../../compiler/bir/types.blood)
after type and ownership checking and refuses the function with the
offending op or type named.

### Kernel IR

After the subset check, lowering produces one kernel module. Codegen reads
only this IR.

- Module: one or more entries. No PTX version or target in the IR.
- Entry: name, parameter list (`Ptr` or `U32`), blocks of ops, terminators
  `Jump`, `Branch`, `Return`.
- Values: `u32`, `i32`, `pred`, and 64-bit global addresses.
- Ops: the six thread builtins; parameter load; wrapping `add`/`sub`/`mul`
  / `mad` on `u32`; `and`, `or`, `xor`, `not`, `shl`, and `shr`;
  `min`/`max`; compare; convert `u32` index to a byte offset; global load
  of `u32` or `i32`; global store of `u8` or `i32`; `dot4_i8`. The IR
  carries every bitwise op the source subset allows, including the
  `and`/`not` pair MNIST needs for `& ~3`.
- Every global address is a pointer parameter plus a byte offset.
- The IR is shaped so later training ops, such as gradients and optimizer
  updates, can be added as new ops. This pass does not implement them.

The NVIDIA printer emits `.version 5.0`, `.target sm_61`,
`.address_size 64`, `.visible .entry`, `.param` loads, counted registers,
predicated branches, and `dp4a.s32.s32`. Emitted PTX does not need to be
byte-identical to the current hand-written string. It must implement the
same math, layout, and ABI so scores match.

## Hand-off to the existing host

Thread 1 adds this compiler command. It does not exist yet:

```text
blood build --emit ptx ENTRY -o OUT.ptx
```

`ENTRY` is a `@kernel` function. The command writes PTX text and does not
link NVIDIA headers or libraries. Host `blood build` of ordinary programs
stays on the current LLVM path.

Generated PTX is embedded as a C string in a generated header,
`pkg/gpu/nvidia/dense_ptx.h`, included by `direct.c`. The hand-written
`kernel[]` stays in `direct.c`. A build switch selects which string is
passed to `cuModuleLoadData`: generated PTX, or the hand-written reference.
The hand-written path is a reference so a later comparison can load it. It
is not one of the three timed variants.

The host still:

1. Loads `nvcuda.dll` with `LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32)`.
2. Resolves driver functions with `GetProcAddress`.
3. Passes the selected PTX text to `cuModuleLoadData`.
4. Looks up `dense` with `cuModuleGetFunction` and launches with
   `cuLaunchKernel`.

RabbitBlood itself gains no CUDA Toolkit, NVRTC, or new Microsoft
dependency. No NVIDIA header, `cuda.lib`, or toolkit file is linked. The
RabbitBlood host build still needs only the existing Windows C toolchain.
The Direct3D 11 fallback must not load any CUDA library.
`cuModuleLoadData` remains the only compiler the installed machine needs
on the current NVIDIA route. Until generated PTX matches the smoke
networks, the default selection stays the hand-written string.

## Threads

Owners are unassigned until the coordinator names them.

### 1. PTX codegen in the RabbitBlood compiler

Status: starting now. Depends on this plan.

- Add `@kernel`, the subset checker, kernel IR, the PTX printer, and
  `blood build --emit ptx` under `compiler/`. Keep host LLVM emission
  unchanged for ordinary functions.
- Refuse a kernel that leaves the subset. Do not silently drop an op.
- Thread 1 does not wait on the MNIST `dense` kernel from thread 2.
  Acceptance uses a minimal test kernel written in the subset: thread
  indices, a global load and store, a counted loop, `dot4_i8`, and
  `& ~3`. Compiling that kernel emits PTX with `.version 5.0`,
  `.target sm_61`, `.address_size 64`, and a `.visible .entry`. A kernel
  that allocates, calls a normal function, or uses a float is refused.
  Tests run with no GPU. Structure the printer so the external prototype
  can be compared later. Do not implement Tensor Core kernels now.

### 2. RabbitBlood MNIST kernel and host wiring

Depends on thread 1. Thread 2 writes the MNIST kernel after thread 1 is
accepted on the minimal test kernel.

- Write `dense` in Blood under `pkg/gpu/nvidia` using the subset.
- Keep packing, page-locked upload, one launch per layer, and the score
  download as they are in `direct.c`.
- Embed generated PTX as `dense_ptx.h`. Keep hand-written `kernel[]`
  selectable as the reference path.
- After scores match, the default selection loads the generated PTX
  through the existing `cuModuleLoadData` path.
- Acceptance: `gpu.nvidia.smoke` still exits 0 on a card, and the host
  package still builds with no NVIDIA headers or libraries.

### 3. CUDA C++ port of the same kernel

Status: in progress. Independent of threads 1 and 2. Same math and layout.

- One thread per output neuron per image, `dp4a`, weight word
  `p * neurons + j`, batch of 1,000, page-locked upload, one launch per
  layer, 10,000 scores copied back.
- This port is only an external benchmark baseline. It stays isolated
  under `pkg/gpu/nvidia/cuda` and is never required to build RabbitBlood.
  It is not linked into the RabbitBlood host. The RabbitBlood path keeps
  runtime loading of `nvcuda.dll`.
- Acceptance: on the same inputs, every INT32 score matches the CPU
  reference and the Direct3D 11 result.

### 4. Benchmark harness and scripts

Depends on threads 2 and 3.

The three timed variants are:

1. The RabbitBlood-generated kernel.
2. The same CUDA C++ kernel built with `nvcc`.
3. That same CUDA C++ kernel built with Rysana's `ftlc-cuda`.

The hand-written PTX path in `direct.c` may stay as a reference. It is not
one of the three timed variants.

- Extend [`bench/gpu`](../../bench/gpu) with a harness that times those
  three variants on the same MNIST net.
- Add a Windows script that builds and runs the RabbitBlood variant and the
  `nvcc` variant.
- Add a Linux or WSL2 script that builds and runs the `nvcc` variant against
  the `ftlc-cuda` variant.
- Same timing boundaries for every variant: host copy into page-locked
  memory, upload, 3 launches, download, sync, output copy. CPU verify is
  outside the timed region.
- One round is one pass over the 10,000 test images as 10 batches of 1,000.
  Round 0 is warm-up and is discarded. Report the median of rounds 1
  through 8.
- Export all 100,000 scores. Verify every variant against the CPU result
  and the Direct3D 11 result. A mismatch fails the run. Faster is useful
  only when accuracy holds.
- Benchmarks must be reproducible and public. The README records the
  commands, inputs, and result-file location. Timings stay out of docs.
- Fail hard if there is no GPU.
- Write timings only to result files. Never commit timings. Never claim
  numbers a VM cannot measure. Seb runs this on his RTX 4070 SUPER. The
  bench README explains how he runs it and where the result files land.
- Record compiler, driver, and commit versions in the result file.
- Fixed arch flags. Pass `-arch=sm_89` to `nvcc` and to `ftlc-cuda`.
  `ftlc-cuda` defaults to `sm_100`.
- `MODEL_DIR` (`weights.bin`, `pixels.bin`, `expect.bin`, `labels.bin`) is
  not in the repo. Add a reproducible generator if that can be done without
  committing a large dataset.
- Acceptance: the harness runs the three variants under those rules, fails
  on a missing GPU or a wrong score, writes timings only to the result
  files named in the README, and the two scripts cover the Windows and
  Linux/WSL2 builds above.

### 5. Tests and CI

Depends on thread 1. Host wiring tests join when thread 2 lands.

- Subset acceptance and refusal tests.
- Deterministic PTX text checks for the thread 1 minimal test kernel.
  MNIST `dense` PTX checks join when thread 2 lands.
- A CPU interpreter of the kernel IR (or of the documented PTX subset) that
  runs small networks and compares scores to the existing 64-bit reference.
- Existing `gpu.nvidia` tests that never open a card keep passing.
- Acceptance: those tests pass on a Linux VM with no NVIDIA driver. CI does
  not require a GPU.

## What a VM can check, and what needs the card

A Linux VM with no GPU can:

- Build the compiler and run the subset, refusal, and PTX text tests.
- Interpret the kernel IR on small networks and on the packing edges the
  smoke program already uses (widths and row counts on both sides of a
  word and a block).
- Confirm `direct.c` still compiles with no NVIDIA headers, and that the
  load path still names `nvcuda.dll` and `cuModuleLoadData`.
- Confirm the CUDA C++ source matches the layout and launch contract by
  reading it. The VM cannot compile that port unless a CUDA toolkit is
  present, and it cannot run it.

Only Seb, on Windows with an RTX 4070 SUPER (`sm_89`), can:

- JIT the generated PTX with the installed driver and run
  `gpu.nvidia.smoke`.
- Run the MNIST batch on the card and confirm every score.
- Time the three variants: the RabbitBlood-generated kernel, the CUDA C++
  kernel built with `nvcc`, and that kernel built with Rysana's
  `ftlc-cuda`. The hand-written PTX path may be timed as a reference only.
  Those timings stay out of the docs and out of the repo.

## Constraints later threads must follow

- Keep runtime loading of `nvcuda.dll` from System32. Do not link NVIDIA
  headers or libraries into the RabbitBlood host. Add no CUDA Toolkit,
  NVRTC, or new Microsoft dependency to RabbitBlood itself.
- Keep `@kernel` and its builtins backend-neutral. No PTX names in the
  surface language.
- Keep the Direct3D 11 fallback free of any CUDA library load.
- Priority target: Windows x64, consumer NVIDIA, RTX 4070 SUPER (`sm_89`).
  ARM64 is dropped.
- Finish fast inference first. Leave room in the kernel IR for later
  training ops. Do not implement Tensor Core kernels in this pass. Keep
  the generic fallback beside any future Tensor Core path.
- Verify every variant against CPU and Direct3D 11 results.
- Benchmarks stay reproducible and public. Do not touch `site/`. Do not
  publish releases. Do not put benchmark numbers in any doc.
- Keep Anomaly credited for Blood.
- Keep the MNIST facts in this plan: layout, `dp4a`, batch, page-locked
  copy, one launch per layer, score copy-back, `sm_61` PTX, comparison on
  `sm_89`.
- Do not implement a full BIR-to-PTX backend or an LLVM NVPTX backend
  unless this plan is revised.

## Current status

| Thread | Status |
| --- | --- |
| Plan | Done. This file. |
| 1. PTX codegen | Starting now. |
| 2. MNIST kernel and host wiring | Not started. |
| 3. CUDA C++ port | In progress. |
| 4. Benchmark harness | Not started. |
| 5. Tests and CI | Not started. |
