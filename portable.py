"""Link self-contained Blood f64 kernels for Windows and Android from a trusted SDK."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile


TARGETS = {
    "windows-arm64": "aarch64-pc-windows-msvc",
    "aarch64-linux-android28": "aarch64-unknown-linux-android28",
    "windows-x64": "x86_64-pc-windows-msvc",
}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def inspect_pe(data, arm=True):
    def word(offset):
        return struct.unpack_from("<I", data, offset)[0]

    pe = word(60)
    machine, count, _, _, _, size, flags = struct.unpack_from("<HHIIIHH", data, pe + 4)
    base = pe + 24
    require(data[:2] == b"MZ" and data[pe:pe+4] == b"PE\0\0" and
            machine == (0xaa64 if arm else 0x8664) and flags & 0x2000 and
            size >= 240 and data[base:base+2] == b"\x0b\x02" and word(base+16) == 0 and
            word(base+108) >= 16 and not any(word(base+112+i*8) for i in (1, 9, 13, 14)),
            "Unexpected DLL architecture, entry point or runtime dependency")
    sections = []
    for i in range(count):
        s = base + size + 40*i
        address, length, raw = struct.unpack_from("<III", data, s+12)
        require(raw + length <= len(data) and word(s+36) & 0xa0000000 != 0xa0000000,
                "Invalid or writable executable PE section")
        sections.append((address, data[raw:raw+length], bool(word(s+36) & 0x20000000)))

    def offset(rva):
        for i, (addr, block, _) in enumerate(sections):
            if addr <= rva < addr + len(block):
                return word(base + size + 40*i + 20) + rva - addr
        raise ValueError("Missing export section")

    directory = offset(word(base+112))
    n, names, funcs, labels, ordinals = struct.unpack_from("<5I", data, directory+20)
    require(0 < n == names <= 1024, "Unexpected unnamed DLL exports")
    exports = {}
    for i in range(n):
        start = offset(word(offset(labels)+i*4))
        label = data[start:data.index(b"\0", start)].decode("ascii")
        index = struct.unpack_from("<H", data, offset(ordinals)+i*2)[0]
        require(index < n, "Invalid DLL ordinal")
        exports[label] = word(offset(funcs)+index*4)
    return exports, sections


def inspect_elf(data):
    require(data[:7] == b"\x7fELF\x02\x01\x01" and data[16:20] == b"\x03\0\xb7\0",
            "Expected an AArch64 ELF shared library")
    ph, sh = struct.unpack_from("<QQ", data, 32)
    psize, pn, ssize, sn = struct.unpack_from("<HHHH", data, 54)
    sections, exports = [], {}
    for i in range(pn):
        kind, flags, raw, addr, _, size, _, align = struct.unpack_from("<II6Q", data, ph+i*psize)
        require(raw + size <= len(data), "Truncated ELF segment")
        if kind == 1:
            require(align >= 16384 and (addr-raw) % 16384 == 0 and flags & 3 != 3,
                    "Invalid page alignment or writable executable segment")
            sections.append((addr, data[raw:raw+size], bool(flags & 1)))
        if kind == 2:
            for j in range(raw, raw+size, 16):
                tag, value = struct.unpack_from("<QQ", data, j)
                if not tag:
                    break
                require(tag not in (1, 12, 13, 22, 25, 26), "External dependency or initializer")
        if kind == 0x6474e551:
            require(not flags & 1, "Executable stack")
    for i in range(sn):
        s = sh+i*ssize
        if struct.unpack_from("<I", data, s+4)[0] != 11:
            continue
        pos, size, link = struct.unpack_from("<QQI", data, s+24)
        strings = struct.unpack_from("<Q", data, sh+link*ssize+24)[0]
        for j in range(pos+24, pos+size, 24):
            name, info, _, idx, addr = struct.unpack_from("<IBBHQ", data, j)
            require(idx and info == 0x12, "Unexpected dynamic symbol")
            start = strings + name
            exports[data[start:data.index(b"\0", start)].decode("ascii")] = addr
    return exports, sections


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def invoke(command, cwd, env):
    subprocess.run(command, cwd=cwd, env=env, check=True, timeout=180)


def link(root, sdk, target, source, requested):
    triple = TARGETS[target]
    windows = target.startswith("windows")
    compiler = sdk / "bin/rabbitblood.exe"
    tools = sdk / "bin/rabbit-toolchain"
    clang = tools / "clang.exe"
    linker = tools / "lld-link.exe"
    src = root / "src"
    (src / ".git").mkdir(parents=True)
    (root / "cache").mkdir()
    (src / "package.blood").write_bytes(
        b'Package { name: "sample", entry: "sample.main", ffi: Ffi { symbols: ["rb_*"] } }')
    (src / "main.blood").write_bytes(source)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("BLOOD_")
           and k.upper() not in {"LINK", "_LINK_", "LIB", "LIBPATH", "CL", "_CL_", "CCC_OVERRIDE_OPTIONS"}}
    env.update(BLOOD_JOBS="4", BLOOD_THREADS="4", BLOOD_CC=str(clang), BLOOD_DB=str(root / "db"), BLOOD_CACHE_DIR=str(root / "cache"),
               BLOOD_STD_STORE=str(sdk / "share/blood/std-store"))
    ir = root / "ir"
    invoke([compiler, "build", "sample.main", "--target", target, "--emit", "ir", "-o", ir], src, env)
    objects, signatures = [], {}
    for part in sorted(ir.glob("*-shard_[0-9]*.ll")):
        lines = part.read_text(encoding="utf8").splitlines()
        require(f'target triple = "{triple}"' in lines[:8], "Unexpected Blood IR target")
        for line in lines:
            match = re.match(r"define ccc double @(rb_[A-Za-z0-9_]+)\(([^)]*)\)", line)
            if not match or match[1] not in requested:
                continue
            args = match[2].split(", ")
            require(1 <= len(args) <= 8 and all(re.fullmatch(r"double %p\d+", a) for a in args)
                    and match[1] not in signatures, "Expected unique f64 kernel with 1-8 f64 arguments")
            signatures[match[1]] = len(args)
        obj = part.with_suffix(".obj" if windows else ".o")
        invoke([clang, "--no-default-config", "--target="+triple, "-O3", "-ffunction-sections",
                "-fdata-sections", *([] if windows else ["-fPIC"]), "-c", part, "-o", obj], root, env)
        objects.append(obj)
    require(signatures.keys() == set(requested), "Missing export or unsupported signature")
    dist = root / "dist"
    dist.mkdir()
    if windows:
        machine = "arm64" if target == "windows-arm64" else "x64"
        if machine == "x64":
            # Supply the MSVC floating-point marker from the staged x64 CRT.
            objects.append(tools / "lib/libcmt.lib")
        output = dist / "compute.dll"
        invoke([linker, "/dll", "/noentry", "/nodefaultlib", "/opt:ref", "/Brepro", "/machine:"+machine,
                *["/export:"+s for s in requested], "/out:compute.dll", *objects], dist, env)
        exports, sections = inspect_pe(output.read_bytes(), machine == "arm64")
    else:
        output = dist / "libcompute.so"
        script = root / "exports.map"
        script.write_text("{global: "+"; ".join(requested)+"; local: *;};", encoding="ascii")
        invoke([linker, "-flavor", "gnu", "-shared", "--gc-sections", "--no-undefined",
                "--version-script="+str(script), "-z", "max-page-size=16384", "-z", "noexecstack",
                "-soname", output.name, "-o", output, *objects], root, env)
        exports, sections = inspect_elf(output.read_bytes())
    require(exports.keys() == signatures.keys() and all(
        any(code and a <= addr < a+len(block) for a, block, code in sections)
        for addr in exports.values()), "Incorrect export table")
    return signatures


def build(sdk, source, output, symbols, host=False):
    require(symbols and len(symbols) == len(set(symbols)) and
            all(re.fullmatch(r"rb_[A-Za-z0-9_]+", s) for s in symbols), "Expected unique rb_ names")
    require(not output.exists(), "Use a new output directory")
    output.parent.mkdir(parents=True, exist_ok=True)
    payload = source.read_bytes()
    with (tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as work,
          tempfile.TemporaryDirectory(dir=output.parent) as temp):
        root = Path(work).resolve()
        result = Path(temp) / "result"
        result.mkdir()
        signatures = None
        for i, target in enumerate(TARGETS):
            if target == "windows-x64" and not host:
                continue
            current = link(root / str(i), sdk, target, payload, symbols)
            require(signatures is None or signatures == current, "Mismatched target signatures")
            signatures = current
            shutil.copytree(root / str(i) / "dist", result / target)
        header = '#pragma once\n#ifdef __cplusplus\nextern "C" {\n#endif\n'
        for s in symbols:
            header += f"double {s}({', '.join(['double'] * signatures[s])});\n"
        header += '#ifdef __cplusplus\n}\n#endif\n'
        (result / "compute.h").write_bytes(header.encode("ascii"))
        manifest = dict(source=hashlib.sha256(payload).hexdigest(), exports=signatures,
                        tools={p: digest(sdk / "bin" / p) for p in (
                            "rabbitblood.exe", "rabbit-toolchain/clang.exe", "rabbit-toolchain/lld-link.exe")},
                        files={p.relative_to(result).as_posix(): digest(p)
                               for p in sorted(result.rglob("*")) if p.is_file()})
        (result / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="ascii")
        result.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("symbols", nargs="+")
    parser.add_argument("--sdk", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--host", action="store_true", help="also build Windows x64 for native checks")
    args = parser.parse_args()
    build(args.sdk.resolve(), args.source, args.out.resolve(), args.symbols, args.host)
