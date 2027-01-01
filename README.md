<div align="center">

<h1><img src="docs/assets/rabbitblood/svg/rabbitblood.svg" alt="RabbitBlood" width="580"></h1>

**Native Windows tools, and small INT8 neural nets on NVIDIA GPUs through the CUDA driver or Direct3D 11**

[Compiler integration](https://github.com/RabbitCodexx/rabbitblood/tree/integration/compiler) · [Build the SDK](https://github.com/RabbitCodexx/rabbitblood/blob/windows/native-kit/README.md) · [GPU inference](#nvidia-inference-through-direct3d-11) · [Benchmarks](#what-we-measured) · [Press kit](docs/assets/rabbitblood/)

</div>

> **All credit for the original Blood language goes to [Anomaly](https://github.com/anomalyco) and [the Blood contributors](https://github.com/anomalyco/blood/graphs/contributors).** They created the language, self-hosting compiler, standard library, tools and original documentation. RabbitBlood is an independent fork maintained by [RabbitCodexx](https://github.com/RabbitCodexx). Blood is [MIT licensed](LICENSE), copyright © 2026 Anomaly. Visit [blood-lang.org](https://blood-lang.org) for the official project.

## Why RabbitBlood exists

Our goal is a **universal programming language** that lets developers use Blood for a desktop application, its command-line tools and the AI models it runs. We’re starting with native Windows x64 development. We want the same source to travel across machines, with the compiler and runtime choosing the hardware each machine can use. Platform coverage is still a work in progress.

We also want to help Blood improve by sharing reproducible benchmarks, small test cases and focused fixes with the upstream community.

## NVIDIA inference through Direct3D 11

The [Windows integration branch](https://github.com/RabbitCodexx/rabbitblood/tree/integration/compiler/pkg/gpu/d3d11) runs supported INT8 inference on NVIDIA GPUs through Direct3D 11. **No CUDA Toolkit, CUDA runtime or cuBLAS is required.** The application uses Windows and the installed graphics driver.

For a supported two-layer network, the compiler selects a Windows implementation that keeps the hidden layer on the GPU. The first shader writes the activations into a buffer that the next shader reads directly. Only the inputs and final scores cross the CPU/GPU boundary during a warmed inference. The automatic policy checks results against the CPU and measures both paths before switching.

On a GeForce RTX 4070 SUPER, a trained digit classifier processed a batch of 1,797 images in **0.142 ms** on the warmed GPU versus **1.751 ms** on the RabbitBlood CPU path. Both returned the same scores and classified **97.83%** correctly. For a single image, the CPU was faster and automatic mode stayed on CPU. The first GPU plan took about a quarter of a second to start.

[Read the measurements and limitations](https://github.com/RabbitCodexx/rabbitblood/tree/274c588e33938123273c69b5262f8cb6f7653405/pkg/gpu/d3d11) · [UCI handwritten digit dataset](https://doi.org/10.24432/C50P49) · [Download the press kit](https://raw.githubusercontent.com/RabbitCodexx/rabbitblood/main/docs/assets/rabbitblood/RabbitBlood-Press-Kit.zip)

## Direct NVIDIA inference (experimental)

The [`gpu/nvidia-direct`](https://github.com/RabbitCodexx/rabbitblood/tree/gpu/nvidia-direct) branch adds a faster GPU path, [`gpu.nvidia`](https://github.com/RabbitCodexx/rabbitblood/tree/gpu/nvidia-direct/pkg/gpu/nvidia). It sends our own GPU code straight to the NVIDIA driver instead of going through Direct3D. It uses NVIDIA’s CUDA driver library, `nvcuda.dll`, which is installed with the graphics driver. We haven’t yet tested it on a PC that has never had the CUDA Toolkit. When the NVIDIA path isn’t available, automatic mode tries Direct3D 11 and then stays on the CPU.

This is a different test from the digit classifier above, with other images, another network and another batch size. On the same RTX 4070 SUPER, once warmed up, 1,000 MNIST images took:

| Path | Time per 1,000 images |
| --- | ---: |
| Direct NVIDIA | **0.145 ms** |
| Direct3D 11 | 0.210 ms |
| Our own CPU code, 16 threads | 0.962 ms |

Every score for all 10,000 test images matched an independent reference. Starting the GPU and answering the first batch took about 59 ms, so the CPU is faster for short jobs. Only INT8 dense networks are supported, and only this one graphics card has been tested.

[Build it and run the check](https://github.com/RabbitCodexx/rabbitblood/blob/gpu/nvidia-direct/pkg/gpu/nvidia/README.md#build-it-and-check-your-card) · [Read the measurements and limitations](https://github.com/RabbitCodexx/rabbitblood/blob/gpu/nvidia-direct/pkg/gpu/nvidia/README.md#measured)

## Choose a branch

- **`main`** is the public starting point. It keeps the original Blood source tree. [`dev`](https://github.com/RabbitCodexx/rabbitblood/tree/dev) preserves the snapshot used to start this branch.
- **[`integration/compiler`](https://github.com/RabbitCodexx/rabbitblood/tree/integration/compiler)** combines the Windows compiler work and tested fixes for review. [`windows/native-sdk`](https://github.com/RabbitCodexx/rabbitblood/tree/windows/native-sdk) retains the SDK 17 compiler history.
- **[`gpu/nvidia-direct`](https://github.com/RabbitCodexx/rabbitblood/tree/gpu/nvidia-direct)** builds on `integration/compiler` and adds the experimental [direct NVIDIA path](#direct-nvidia-inference-experimental).
- **[`windows/native-kit`](https://github.com/RabbitCodexx/rabbitblood/tree/windows/native-kit)** contains the packaging tools and examples. The [SDK guide](https://github.com/RabbitCodexx/rabbitblood/blob/windows/native-kit/SDK.md) covers installation and usage. No installer is published yet, so you need a Windows toolchain to build one from source.

## What we’ve built

| Area | Work in this fork |
| --- | --- |
| Windows x64 | [SDK packaging](https://github.com/RabbitCodexx/rabbitblood/blob/windows/native-kit/Build.ps1), automatic Clang discovery, an offline guide, [native widgets and layouts](https://github.com/RabbitCodexx/rabbitblood/tree/windows/native-kit/sources/widgets) and [CPython module generation](https://github.com/RabbitCodexx/rabbitblood/blob/windows/native-kit/rbpython.py). |
| Editor | [Language server improvements](https://github.com/RabbitCodexx/rabbitblood/tree/windows/native-sdk/compiler/drive/lsp) for expression types, trait completion, cross-file references and rename checks. Recent work speeds up edits that mix project methods with standard library calls. |
| CPU performance | [RabbitDM](https://github.com/RabbitCodexx/rabbitblood/blob/windows/native-kit/SDK.md) uses offline measurements to choose when eligible loops should run in parallel. Other experiments cover SIMD transforms, [INT8 projections and matrix multiplication](https://github.com/RabbitCodexx/rabbitblood/tree/windows/native-sdk/pkg/blas). |
| ARM64 | A [cross-build tool](https://github.com/RabbitCodexx/rabbitblood/blob/windows/native-kit/portable.py) produces Windows DLLs and Android shared libraries with a C header for [self-contained floating-point functions](https://github.com/RabbitCodexx/rabbitblood/blob/windows/native-kit/sources/compute.blood). |

## What we measured

On one Windows x64 machine, the median time to see an updated document symbol after a mixed edit fell **62%**, from 279 ms in SDK 16 to 106 ms in SDK 17. The compiler now looks up methods for known receiver types before searching the wider library. Ambiguous calls still use the full resolver.

| Median elapsed time, lower is better | [Blood baseline](https://github.com/anomalyco/blood/commit/a32e09aa2251ea4b6508dac260d5becd4f2c07ac) | [SDK 16](https://github.com/RabbitCodexx/rabbitblood/commit/82587402ac9be20d32e932d51b713d10aa9f5ecc) | [SDK 17](https://github.com/RabbitCodexx/rabbitblood/commit/a9d6ea20f626fc05e428ab9f63a04a478ab3dbdb) |
| --- | ---: | ---: | ---: |
| Editor change with project methods and `Vec.len` | 279 ms | 279 ms | **106 ms** |
| Warm release build, unchanged input | 345 ms | 292 ms | 281 ms |
| Warm release build after an edit | 429 ms | 388 ms | 385 ms |
| Type check after an edit | 104 ms | 104 ms | 111 ms |

The [editor benchmark](https://github.com/RabbitCodexx/rabbitblood/blob/19c392adea47901c6622eeed053634e34f2c5cc2/editor_bench.py) used `--mixed` and 40 measured edits per compiler across four sessions. The [build benchmark](https://github.com/RabbitCodexx/rabbitblood/blob/19c392adea47901c6622eeed053634e34f2c5cc2/warm_bench.py) used nine measured pairs per mode and rotated compiler order. The editor result was consistent. Build times varied, and the type-check median got worse. These timings measure development tasks on pinned revisions.

## Ownership and sensitive data

The integration branch brings in Anomaly’s [read-only slice checks](https://github.com/anomalyco/blood/commit/51644927843cbd54d06284607ad34b2c28c3897f) and [JSON and key redaction](https://github.com/anomalyco/blood/commit/f462365d7d5e5b87bb05292fc1243b878156e73e). RabbitBlood extends redaction to prepared AES-GCM state. These changes cover specific cases. The [security policy](.github/SECURITY.md) still applies. Ownership checking has known gaps, and cryptography and TLS remain unaudited and unsuitable for production.

## Work in progress

- **Faster feedback.** Investigate the slower type-check result, repeated Windows linking, save latency and reference searches.
- **Correctness.** Expand ownership and rename tests, particularly for borrowed values, nested types and generics. Check optimized loops against scalar results before widening eligibility.
- **ARM64 devices.** The [sample checks](https://github.com/RabbitCodexx/rabbitblood/blob/windows/native-kit/portable_checks.py) passed 3,030 numeric cases per target on native Windows x64 and emulated Windows and Android ARM64. Full applications, native ARM64 compiler hosts and physical-device testing remain open.

Report RabbitBlood problems in [this repository’s issues](https://github.com/RabbitCodexx/rabbitblood/issues), not to Anomaly. To help reproduce a result, include the branch, commit, toolchain, CPU, input and expected output. For the original language, follow [Blood’s contribution guidance](https://github.com/anomalyco/blood#issues-and-license).

---

## Original Blood README

The original project’s documentation follows. Its installation instructions, benchmarks and contribution guidance refer to upstream Blood.

<div align="center">

<img src="docs/assets/blood.svg" alt="Blood" width="320">

**A stupidly fast language for building anything.**

[Website](https://blood-lang.org) · [Get started](#get-started) · [Guide](docs/guide/README.md) · [Examples](examples/README.md)

</div>

<p align="center">
  <a href="README.md">English</a> |
  <a href="README.zh.md">简体中文</a> |
  <a href="README.zht.md">繁體中文</a>
</p>

https://github.com/user-attachments/assets/57507bdd-90f0-4909-9957-9301376fa681

> [!WARNING]
> **Blood is early pre-alpha and will change a lot, with no backward compatibility before 1.0.**
> The ownership checker has [known gaps](.github/SECURITY.md#what-blood-does-and-doesnt-protect). The cryptography and TLS are unaudited. **Do not use them in production.**

Blood is a general-purpose programming language. It compiles to native code and WebAssembly.

- **Incremental checks.** `blood check` reuses earlier results, and `blood test` skips tests whose results can't have changed. In Blood's own 3.6 million lines, checking a one-line change to a compiler function took about 0.2 seconds.
- **Easy to test.** Functions list the services they use, such as the file system or the clock, so tests can replace them. The compiler resolves service calls at compile time.
  - **Property-based testing** runs a test with generated input and shrinks failures to small examples.
  - **Model checking** tests a condition in every reachable state of a finite model, using the [`verify`](pkg/verify/) library.
- **Memory safety.** Blood checks ownership at compile time, with no garbage collector and no lifetime parameters.
- **Structured concurrency.** Tasks can race, run in parallel or have a time limit. A scope waits for all of its tasks before it returns.
- **Compile-time code generation.** `@derive` generates JSON, command-line and HTTP code.
- **Batteries included.** The repository includes libraries for [native UI, SQL, HTTP and more](#batteries-included).
- **Small WebAssembly.** Our benchmark module is [25% to 27% smaller than the Rust version](bench/wasm/README.md#size) after gzip compression.

## Get started

Run these commands in a terminal:

```sh
curl -fsSLO https://github.com/anomalyco/blood/raw/HEAD/tools/install/install.sh &&
  sh install.sh
export PATH="$HOME/.blood/bin:$PATH"

blood new hello && cd hello
blood test
blood run
```

Or paste this prompt into your coding agent:

```text
Set up Blood from https://github.com/anomalyco/blood and read its skill.
```

| Platform | Needs |
|---|---|
| macOS 15+ on Apple Silicon | Xcode Command Line Tools |
| Linux x86-64 | glibc 2.27+, Clang 16+, an Intel Haswell or AMD Zen CPU or newer |
| Linux arm64 | glibc 2.27+, Clang 16+, an AWS Graviton2 or Raspberry Pi 5 CPU or newer |
| Windows 10/11 x86-64 | Experimental, see the [Windows guide](docs/windows-bootstrap.md) |

To build for older CPUs, set `BLOOD_CPU=generic`. WebAssembly builds need `wasm-ld`. See [`docs/targets.md`](docs/targets.md) for all `--target` values.

On macOS and Linux, `blood update` installs the latest release, and Blood downloads the compiler version a project pins if you don't have it. On Windows, run the installer again. Blood sends no usage data and never checks for updates by itself.

Starting in v0.0.23, Blood keeps its cache outside your projects, in `~/.cache/blood` (`%LOCALAPPDATA%\blood\cache` on Windows). See [how to move, limit or clear it](docs/compiler-workflow.md#the-cache).

## Examples

Paste an example at the end of `main.blood` in the `hello` project and run `blood test`.

### Replace a service in a test

`provide` gives `page_size` an in-memory file system for this test.

```rust
fn page_size() -> u64 needs { std.sys.Fs } {
    let text = std.sys.Fs.read_text("page_size.txt") ?? ""
    std.num.parse_u64(text.trim()) ?? 25
}

test "read the page size from a file" {
    provide { std.sys.MemFs } {
        std.sys.write_text("page_size.txt", "50\n")?
        assert page_size() == 50
    }
}
```

### Find a pagination error

This property test fails because `page_count` rounds down when the last page is partly full.

```rust
fn page_count(rows: u64) -> u64 { rows / 25 }

test "all rows fit on the pages" (seed: u64, mut random: std.Tape) {
    let rows = random.pick(1000)
    assert page_count(rows) * 25 >= rows
}
```

With seed 0, `blood test` shrinks the input from 535 rows to 1 row. Running the printed `--replay` command shows `assertion_failed: 0 < 1`.

### Race two requests

`race` takes the first result, cancels the other simulated request and waits for it to stop.

```rust
test "the faster replica responds first" {
    provide { std.tasks.Tasks.Deterministic } {
        let source = race {
            { std.tasks.sleep(std.time.millis(40))?; "primary" },
            { std.tasks.sleep(std.time.millis(10))?; "replica" },
        }
        assert source == "replica"
    }
}
```

## Batteries included

Blood has its own libraries for native UI, databases, networking, data formats, compression and more. They live in the same repository as the compiler.

### Native apps

The `ui` library draws native windows on the GPU and includes controls, layout, text and animation.

<img src="docs/assets/ui.png" alt="A release checklist app with four switches, a progress bar and a Publish button" width="400">

This code draws the switches and the button, and handles their clicks. The [whole app](pkg/ui/examples/checklist.blood) is 59 lines.

```rust
v.col("card", ui.Box { style: card }) { mut v =>
    for i in 0..4u64 {
        if i > 0 { ui.kit.divider_h(mut v, "d${i}", .Dark) }
        ui.kit.switch(mut v, ITEMS[i], ITEMS[i], s.done[i], .Toggle(i), .Dark)
    }
}
ui.kit.button(mut v, "publish", label, btn, .Dark, .Publish)
```

```rust
fn on(mut s: State, move msg: Msg, move cmds: ui.Cmds<Msg>) -> ui.Cmds<Msg> {
    match msg {
        .Toggle(i) => { s.done[i] = !s.done[i]; s.published = false }
        .Publish => s.published = true
    }
    move cmds
}
```

To run the app:

```sh
git clone https://github.com/anomalyco/blood && cd blood
blood run ui.checklist.main
```

On macOS, `ui` needs Xcode Command Line Tools 16.3 or newer. On Linux, it needs Clang 19 or newer, a Vulkan driver, `wgpu-native` v29 in `/usr/local`, and the development packages for Wayland, XCB, xkbcommon, FreeType, HarfBuzz and Fontconfig. Browser apps use the separate [`ui.web`](pkg/ui/web/) package.

### SQL

`sql` maps query results to structs. This example uses `bsqlite`, a SQLite implementation written in Blood. There is also a PostgreSQL client. To use it in a project, [add the packages](docs/guide/packages.md) `sql` and `sql.sqlite`.

```rust
@derive(sql.Row)
struct Order { customer: str, total: i64 }

test "find orders over 100" {
    provide { std.sys.Clock.Live, sql.sqlite.Memory } {
        sql.exec_script("CREATE TABLE orders(customer TEXT, total INTEGER)")?
        let _ = sql.exec(
            "INSERT INTO orders(customer, total) VALUES(?, ?), (?, ?)",
            [sql.text("Acme"), sql.int(45), sql.text("Beacon"), sql.int(180)],
        )?
        let query = "SELECT customer, total FROM orders WHERE total > ?"
        let rows = sql.query_as<Order>(query, [sql.int(100)])?
        assert rows.len() == 1 && rows[0].customer == "Beacon"
    }
}
```

### HTTP and JSON

`@derive(http.Api)` generates a router and a client from one definition. The test calls the API without opening a socket. This example needs the `http` package.

```rust
@derive(std.Json, Eq, Show)
struct User { id: i64, name: str }

@derive(http.Api)
service Users {
    @http.get(path: "/users/{id}")
    fn get(id: i64) -> User
}

layer Users.Live: Users {
    fn get(id: i64) -> User { User { id, name: "Ada" } }
}

test "get a user" {
    provide { Users.Live, Users.Http.App, http.Call.Loopback } {
        assert Users.Http.Client { base: "http://local" }.get(42)?.name == "Ada"
    }
}
```

### More libraries

| Area | Packages |
|---|---|
| Apps and terminals | [`ui`](pkg/ui/), [`tui`](pkg/tui/), [`terminal`](pkg/terminal/), [`vt`](pkg/vt/), [`motion`](pkg/motion/) |
| Databases | [`sql`](pkg/sql/), [`bsqlite`](pkg/bsqlite/), [`pg`](pkg/pg/), [`redis`](pkg/redis/), [`kv`](pkg/kv/) |
| Networking and monitoring | [`http`](pkg/http/), [`grpc`](pkg/grpc/), [`jsonrpc`](pkg/jsonrpc/), [`otel`](pkg/otel/), [`metrics`](pkg/metrics/) |
| Data formats | [`toml`](pkg/toml/), [`yaml`](pkg/yaml/), [`csv`](pkg/csv/), [`cbor`](pkg/cbor/), [`msgpack`](pkg/msgpack/), [`proto`](pkg/proto/), [`md`](pkg/md/) |
| Compression and archives | [`std.compress`](std/compress/) (deflate, gzip, zstd), [`lz4`](pkg/lz4/), [`xz`](pkg/xz/), [`snappy`](pkg/snappy/), [`zip`](pkg/zip/), [`tar`](pkg/tar/) |
| Text | [`regex`](pkg/regex/), [`diff`](pkg/diff/), [`fuzzy`](pkg/fuzzy/), [`syntax`](pkg/syntax/) |
| Images, audio and math | [`image`](pkg/image/), [`audio`](pkg/audio/), [`color`](pkg/color/), [`math`](pkg/math/) |

### Tools

The `blood` command builds, checks, lints, tests, benchmarks and profiles code. It also manages packages and includes a language server. [Editor support](editors/README.md) covers VS Code, Zed, Neovim and Sublime Text.

## Repository

| Directory | Contents |
|---|---|
| [`examples/`](examples/README.md) | Small programs |
| [`apps/`](apps/) | Applications including [`bgrep`](apps/bgrep/), [`bfd`](apps/bfd/) and [`bjq`](apps/bjq/) |
| [`std/`](std/) | Standard library |
| [`pkg/`](pkg/) | First-party packages |
| [`editors/`](editors/README.md) | Editor setup for VS Code, Zed, Neovim and Sublime Text |
| [`compiler/`](compiler/) | Self-hosting compiler |
| [`bench/wasm/`](bench/wasm/README.md) | WebAssembly benchmarks |
| [`skills/blood/`](skills/blood/SKILL.md) | Instructions for coding agents |

## Issues and license

Bug reports and ideas are welcome in [issues](https://github.com/anomalyco/blood/issues). We're not taking outside pull requests. Report security problems [privately](.github/SECURITY.md).

Blood is [MIT licensed](LICENSE).
