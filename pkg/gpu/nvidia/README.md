# Direct NVIDIA compute on Windows

`gpu.nvidia` runs signed INT8 dense networks on an NVIDIA card through
`nvcuda.dll`, the library NVIDIA's graphics driver installs. It does not go
through Direct3D. Building needs no NVIDIA header, import library or separate
GPU compiler. It does use NVIDIA's CUDA driver interface.

An automatic plan tries NVIDIA first, then [Direct3D 11](../d3d11), then
stays on the CPU.

## Use from Blood

Put `blas`, `gpu.d3d11` and `gpu.nvidia` in the workspace, and give the caller
the `.Scheduler` capability and both dependencies with `allow_ffi: true`. The
native code runs with the privileges of the host process.

```blood
namespace example

pub fn main() -> u8 {
    provide { gpu.nvidia.Driver, gpu.d3d11.Device, std.tasks.PoolTasks } {
        let dims = [2u32, 1u32, 1u32, 1u32]
        let weights = [2i8, -1i8, 3i8, -4i8]
        let bias = [3i32, -2i32, 1i32]
        let net = gpu.nvidia.prepare_dense(2, dims, [1u32, 1u32], weights, bias) ?? return 1
        defer { gpu.nvidia.close_dense(move net) }
        let scores = [0i32; 2]
        gpu.nvidia.predict(mut net, [3i8, 1i8, -3i8, 1i8], mut scores) ?? return 2
        if scores[0] == -19 && scores[1] == 1 { 0 } else { 3 }
    }
}
```

The arithmetic, layout and limits are those of `gpu.d3d11.prepare_dense`: one
to eight layers, a bias per channel, ReLU with a right shift and saturation at
127 between layers, and signed INT32 scores. Both implementations refuse any
network whose sums could leave INT32.

| Policy | Meaning |
|---|---|
| `.Auto` | Default. Answer on the CPU until a device has proved itself |
| `.Nvidia` | Require the NVIDIA card. Errors reach the caller |
| `.Direct3d` | Require Direct3D 11 |
| `.Cpu` | Never open a device |

`dense_route(net)` reports `.Cpu`, `.Measuring`, `.Direct3d` or `.Nvidia`.

## How an automatic plan decides

1. A batch below 4,096 outputs in its widest layer or 33,554,432 multiply-adds
   stays on the CPU.
2. The first seven calls never touch the driver. The eighth starts one
   background thread that opens the card, compiles the kernel and checks a
   private one-cell network. The CPU keeps answering.
3. The next four calls run on both. The caller gets the CPU scores and every
   GPU score is compared. One wrong score rules the card out.
4. The card takes over if two of the last three calls saved more than one
   eighth of the CPU time, transfers included.
5. If the card is absent, wrong or too slow, Direct3D 11 is measured the same
   way. Two devices never start at the same time.
6. A later device error is answered on the CPU within the same call.

`prewarm()` starts the same background check early. `trim()` releases the card,
or waits for the last live plan to close.

## What it needs

* Windows x64 and an NVIDIA card with compute capability 6.1 or later.
  Older cards, other vendors and other systems report
  `Unavailable` and use the next path.
* The card's normal graphics driver. The library is loaded from System32 only.
* So far it has only been tested on one PC, and that PC has the CUDA Toolkit
  installed. A PC that never had the toolkit is untested.
* One device, the first the driver lists. `CUDA_VISIBLE_DEVICES` is honored.
* Up to 16 live plans. Calls from several threads are safe and run one at a time.

The default kernel is still the hand-written PTX string `kernel[]` in
[`direct.c`](direct.c). The driver compiles it for the installed card and keeps
the result in its own cache. [`dense_kernel.blood`](dense_kernel.blood) is the
same kernel written in the `@kernel` subset. After building a compiler that
accepts `@kernel`:

```text
blood build --emit ptx gpu.nvidia.dense -o dense.ptx
```

Define `RB_NVIDIA_USE_GENERATED_PTX` and rebuild the host to load
[`dense_ptx.h`](dense_ptx.h) instead of `kernel[]`. Leave the macro unset to
keep the hand-written reference path. Direct3D 11 does not load CUDA libraries.

## Measured

Milliseconds per 1,000 images on a GeForce RTX 4070 SUPER with a Ryzen 7 7700,
driver 617.42, Windows 11. Both classifiers are 784 → 256 → 128 → 10.

| Path | MNIST | Fashion-MNIST | Prepare to first answer |
|---|---:|---:|---:|
| NVIDIA driver | 0.145 | 0.144 | 59 / 57 ms |
| Direct3D 11 | 0.210 | 0.206 | 170 / 169 ms |
| CPU, 16 threads | 0.962 | 0.939 | 1.5 / 1.6 ms |
| Automatic, after switching | 0.145 | 0.144 | 1.6 / 1.6 ms |

Medians of eight fresh processes per path in rotating order on a quiet PC, 400
batches each with the last 150 timed. Transfers are included. All 100,000
scores of each test set matched the CPU and a separate 64-bit reference on
every path. These figures describe this network on this card. They say nothing
about language models or general speed.

With the driver's compile cache off, the first NVIDIA answer took 73 and 68 ms.
The two GPU paths also run different kernels: this one uses the card's `dp4a`
instruction, while the Direct3D 11 shader unpacks each byte first. The gap
between them is not only the cost of the API.

## Build it and check your card

There is nothing to download yet, so build the compiler first. You need:

* 64-bit Windows 10 or 11, Git and PowerShell 7.
* LLVM with Clang 16 or later and `lld-link.exe`. We used 21.1.8.
* Visual Studio Build Tools with the C++ desktop workload and a Windows SDK.

Start from Anomaly's Blood 0.0.26 release. These commands put it in its own
folder, leave your `PATH` alone and use it to build the RabbitBlood compiler.
Blood 0.0.26 cannot parse `@kernel`, so the seed builds the compiler from the
bootstrap workspace, which does not include `pkg/gpu`. Git for Windows provides
`bash` for that staging step. From a clean clone, the earlier seed build took
about seven minutes on a Ryzen 7 7700:

```powershell
git clone --depth 1 -b gpu/nvidia-direct -c core.autocrlf=false -c core.eol=lf -c core.symlinks=false https://github.com/RabbitCodexx/rabbitblood.git
cd rabbitblood
pwsh -File tools\install\install.ps1 -Version 0.0.26 -InstallRoot "$HOME\blood-0.0.26" -NoPathUpdate

$seed = "$HOME\blood-0.0.26\bin\blood.exe"
$root = (Get-Location).Path
$boot = "$HOME\rb-bootstrap-ws"
bash tools/stage-bootstrap-ws.sh $boot $root
Push-Location $boot
& $seed load --stage-only .
& $seed build blood.drive.main -o "$root\blood.exe"
Pop-Location
.\blood.exe load --stage-only .
.\blood.exe build --std-store .\std-store
$env:BLOOD_STD_STORE = (Resolve-Path .\std-store).Path
```

Then, in the same window, check the card with the default hand-written kernel:

```powershell
.\blood.exe build gpu.nvidia.smoke.main --release -o nvidia-check.exe
.\nvidia-check.exe
$LASTEXITCODE
```

Exit 0 means 40 networks from one to eight layers matched a separate 64-bit
implementation. A missing card is an error here. [`bench/gpu`](../../../bench/gpu)
times every path on a real classifier. If the compiler can't find Clang, set
`$env:BLOOD_CC` to the full path of `clang.exe`. The [Windows guide](../../../docs/windows-bootstrap.md)
has more detail.

To compare generated PTX with that hand-written kernel on the same card:

```powershell
.\blood.exe build --emit ptx gpu.probe -o probe.ptx
.\blood.exe build --emit ptx gpu.nvidia.dense -o dense.ptx
# dense.ptx must keep entry dense and nine parameters in host order.

# Generated path: add this flag to pkg/gpu/nvidia/package.blood, then rebuild.
#   common: Link { c_sources: ["direct.c"], c_flags: ["-DRB_NVIDIA_USE_GENERATED_PTX"] }
.\blood.exe build gpu.nvidia.smoke.main --release -o nvidia-generated.exe
.\nvidia-generated.exe
$LASTEXITCODE

# Optional full score compare when MODEL_DIR holds the 10,000-image set:
.\blood.exe build bench.gpu.main --release -o gpu-bench-hand.exe
.\gpu-bench-hand.exe nvidia MODEL_DIR 10
# rebuild with the generated flag, then:
.\blood.exe build bench.gpu.main --release -o gpu-bench-generated.exe
.\gpu-bench-generated.exe nvidia MODEL_DIR 10
```

Both smoke runs must exit 0. Both bench runs check all 100,000 scores against
the reference files and fail on a mismatch. Leave the macro unset to keep the
hand-written `kernel[]` as the default until those card scores match.

## Credits

Blood is by [Anomaly](https://github.com/anomalyco/blood) and its contributors
(MIT). RabbitBlood is an independent fork.

[ksred/blood](https://github.com/ksred/blood/tree/feat/cuda-gpu-compute) (MIT)
has a broader CUDA, NVRTC and cuBLAS binding for Blood. It was studied before
this package was written. No code was taken from it.
