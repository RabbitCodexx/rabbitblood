"""Check Windows and Android ARM64 object generation with a trusted Windows SDK."""
import argparse
import json
import os
import re
from pathlib import Path

from compare import file_hash, run


TARGETS = {
    "windows-arm64": "aarch64-pc-windows-msvc",
    "aarch64-linux-android28": "aarch64-unknown-linux-android28",
}


def validate_header(header, windows):
    if windows:
        # COFF IMAGE_FILE_MACHINE_ARM64, sections present, no optional PE header.
        valid = (len(header) >= 20 and header[:2] == b"\x64\xaa" and
                 header[2:4] != b"\0\0" and header[16:18] == b"\0\0")
    else:
        # ELF64 little-endian, relocatable, EM_AARCH64.
        valid = (len(header) >= 64 and header[:7] == b"\x7fELF\x02\x01\x01" and
                 header[16:20] == b"\x01\x00\xb7\x00")
    if not valid:
        raise ValueError(f"Unexpected object header {header[:20].hex()}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    sdk, out = args.sdk.resolve(), args.out.resolve()
    exe = sdk / "bin/rabbitblood.exe"
    clang = sdk / "bin/rabbit-toolchain/clang.exe"
    out.mkdir(parents=True)
    manifest = dict(compiler=file_hash(exe), clang=file_hash(clang), targets={})
    for target, triple in TARGETS.items():
        root = out / target
        src = root / "src"
        (src / ".git").mkdir(parents=True)
        (root / "cache").mkdir()
        (src / "package.blood").write_bytes(b'Package { name: "sample", entry: "sample.main" }')
        (src / "main.blood").write_bytes(
            b"namespace sample\npub fn step(x: u64) -> u64 { x * 3 + 2 }\n"
            b"pub fn main() -> u8 { if step(13) == 41 { 0 } else { 1 } }\n")
        env = dict(os.environ, BLOOD_CC=str(clang), BLOOD_DB=str(root / "db"),
                   BLOOD_CACHE_DIR=str(root / "cache"),
                   BLOOD_STD_STORE=str(sdk / "share/blood/std-store"))
        ir = root / "ir"
        result, _ = run([exe, "build", "sample.main", "--target", target, "--emit", "ir",
                         "-o", ir], src, env)
        (root / "build.log").write_bytes(result.stderr + result.stdout)
        windows = target == "windows-arm64"
        objects = {}
        for part in sorted(ir.glob("*.ll")):
            if f'target triple = "{triple}"'.encode() not in part.read_bytes().splitlines()[:8]:
                raise ValueError(f"Unexpected target in {part.name}")
            obj = root / part.with_suffix(".obj" if windows else ".o").name
            command = [clang, "--no-default-config", "--target=" + triple, "-O2", "-c"]
            if not windows:
                command.append("-fPIC")
            compiled, _ = run([*command, part, "-o", obj], root, env)
            # Clang qualifies the unversioned Windows triple with its
            # MSVC version. Accept only that specific diagnostic.
            if compiled.stderr and not (windows and re.fullmatch(
                    rb"warning: overriding the module target triple with aarch64-pc-windows-msvc"
                    rb"\d+(?:\.\d+)* \[-Woverride-module\]\r?\n1 warning generated\.\r?\n",
                    compiled.stderr)):
                raise ValueError(compiled.stderr[:500])
            with obj.open("rb") as stream:
                validate_header(stream.read(64), windows)
            objects[obj.name] = file_hash(obj)
        if not objects:
            raise ValueError(f"No IR modules emitted for {target}")
        manifest["targets"][triple] = objects
        print(triple, len(objects), "ARM64 objects verified")
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf8")


if __name__ == "__main__":
    main()
