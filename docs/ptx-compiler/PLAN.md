# PTX compiler plan

Status: design chosen. PTX codegen is starting now. The CUDA C++ port is
already in progress.

Blood is by [Anomaly](https://github.com/anomalyco/blood) and its contributors
(MIT). RabbitBlood is an independent fork. This plan covers compiling a
RabbitBlood GPU kernel to NVIDIA PTX for the existing direct driver path in
[`pkg/gpu/nvidia`](../../pkg/gpu/nvidia).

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
only to PTX. It is not emitted into the host module, and host Blood cannot
call it as an ordinary function.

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
  capability 6.1 stay rejected. The later comparison GPU is `sm_89`.
- One to eight layers, the existing size limits, and the INT32 partial-sum
  bound stay as [`pkg/gpu/nvidia/README.md`](../../pkg/gpu/nvidia/README.md)
  and `direct.c` already state them.

## Kernel subset and IR contract

Thread 1 implements this contract. Thread 2 writes the MNIST kernel against
it.

### Marking and signature

- A kernel is a top-level `fn` marked `@kernel`. Resolve today refuses
  unknown attributes on a `fn` ([`refuse_fn_attr`](../../compiler/resolve/items_more.blood)).
  Thread 1 adds `@kernel` to that allowed set. `compiler/` and `std/` must
  still build with the seed in `.github/release/seed.json`, so those trees
  do not use `@kernel` until the seed is bumped. Kernel source lives under
  `pkg/`.
- The function returns `()`. It has no `needs`, no `fails`, and no generics.
- Parameters are only `u32`, `i32`, `[u32]`, `[i32]`, `[u8]`, `mut [u32]`,
  `mut [i32]`, or `mut [u8]`. Each slice becomes one `.param .u64` (the data
  pointer). Slice lengths are not kernel parameters. The kernel uses the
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
- Wrapping 32-bit `+`, `-`, `*`, `&`, `|`, `^`, `<<`, `>>`. Comparisons.
  `std.num.min` and `std.num.max` on `i32` or `u32`.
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

- `gpu.ptx.tid_x`, `tid_y`, `ntid_x`, `ntid_y`, `ctaid_x`, `ctaid_y`
- `gpu.ptx.dp4a(a: u32, b: u32, acc: i32) -> i32` — four signed bytes in
  each word, little-endian, accumulate into `i32`. Lowers to `dp4a.s32.s32`.

Thread identity in the MNIST kernel is:

```text
channel = ctaid_x * ntid_x + tid_x
row     = ctaid_y * ntid_y + tid_y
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

- Module: PTX version `5.0`, target `sm_61`, address size 64, one or more
  entries.
- Entry: name, parameter list (`Ptr` or `U32`), blocks of ops, terminators
  `Jump`, `Branch`, `Return`.
- Values: `u32`, `i32`, `pred`, and 64-bit global addresses.
- Ops: the six thread builtins; parameter load; wrapping `add`/`sub`/`mul`
  / `mad.lo` on `u32`; `and`; `shr.u32`; `min`/`max`; compare; convert
  `u32` index to a byte offset; `ld.global.u32`, `ld.global.s32`,
  `st.global.u8`, `st.global.s32`; `dp4a.s32.s32`.
- Every global address is `cvta.to.global.u64` of a pointer parameter plus
  a byte offset.

Emitted PTX uses `.visible .entry`, `.param` loads, counted registers, and
predicated branches. It does not need to be byte-identical to the current
hand-written string. It must implement the same math, layout, and ABI so
scores match.

## Hand-off to the existing host

Generated PTX is a NUL-terminated text string. The host still:

1. Loads `nvcuda.dll` with `LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32)`.
2. Resolves driver functions with `GetProcAddress`.
3. Passes the PTX text to `cuModuleLoadData`.
4. Looks up `dense` with `cuModuleGetFunction` and launches with
   `cuLaunchKernel`.

No NVIDIA header, `cuda.lib`, NVRTC, or toolkit file is linked. The build
still needs only the existing Windows C toolchain.

Until generated PTX matches the current kernel on the smoke networks, the
hand-written string in `direct.c` stays the loaded kernel. After that,
thread 2 replaces the string with the compiler output, embedded as a C
string (a generated header included by `direct.c`, or the same bytes written
into the `kernel[]` array). The driver-loading code does not change.
`cuModuleLoadData` remains the only compiler the installed machine needs.

## Threads

Owners are unassigned until the coordinator names them.

### 1. PTX codegen in the RabbitBlood compiler

Status: starting now. Depends on this plan.

- Add `@kernel`, the subset checker, kernel IR, and the PTX printer under
  `compiler/`. Keep host LLVM emission unchanged for ordinary functions.
- Refuse a kernel that leaves the subset. Do not silently drop an op.
- Acceptance: compiling the MNIST `dense` kernel emits PTX with
  `.version 5.0`, `.target sm_61`, `.address_size 64`, `.visible .entry dense`,
  the nine parameters in order, and `dp4a.s32.s32`. A kernel that allocates,
  calls a normal function, or uses a float is refused. Tests run with no GPU.

### 2. RabbitBlood MNIST kernel and host wiring

Depends on thread 1. May draft the kernel source against this contract
before codegen lands; wiring waits for thread 1.

- Write `dense` in Blood under `pkg/gpu/nvidia` using the subset.
- Keep packing, page-locked upload, one launch per layer, and the score
  download as they are in `direct.c`.
- After scores match, load the generated PTX through the existing
  `cuModuleLoadData` path.
- Acceptance: `gpu.nvidia.smoke` still exits 0 on a card, and the host
  package still builds with no NVIDIA headers or libraries.

### 3. CUDA C++ port of the same kernel

Status: in progress. Independent of threads 1 and 2. Same math and layout.

- One thread per output neuron per image, `dp4a`, weight word
  `p * neurons + j`, batch of 1,000, page-locked upload, one launch per
  layer, 10,000 scores copied back.
- This port is a comparison oracle on a machine that has the CUDA toolkit.
  It is not linked into the RabbitBlood host. The RabbitBlood path keeps
  runtime loading of `nvcuda.dll`.
- Acceptance: on the same inputs, every INT32 score matches the Blood host
  reference and the NVIDIA smoke reference.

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
- Timing method: round 0 is warm-up and is discarded. Report the median of
  rounds 1 through 8. Both copies are included: the page-locked upload of
  the batch and the download of the scores. Each timed call is a batch of
  1,000 images. Identical scores are verified on all 10,000 test images.
- The bench README explains how Seb runs this on an RTX 4070 SUPER and
  where the result files land. Do not put timings in any doc. This VM has
  no GPU, so do not invent numbers.
- Acceptance: the harness runs the three variants, fails on a wrong score,
  writes timings only to the result files named in the README, and the two
  scripts cover the Windows and Linux/WSL2 builds above.

### 5. Tests and CI

Depends on thread 1. Host wiring tests join when thread 2 lands.

- Subset acceptance and refusal tests.
- Deterministic PTX text checks for the MNIST kernel.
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
  Those timings stay out of the docs.

## Constraints later threads must follow

- Keep runtime loading of `nvcuda.dll` from System32. Do not link NVIDIA
  headers or libraries into the RabbitBlood host.
- Do not touch `site/`. Do not publish releases. Do not put benchmark
  numbers in any doc.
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
