"""Compare fresh CLI processes reusing their own warm Blood workspaces."""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import time

from compare import digest, file_hash, run


def source(n):
    return ('namespace app\npub fn main() -> u8 { let r = Record { label: "rain" }; '
            'if field(r) == "rain" { ' + str(n) + ' } else { 99 } }\n').encode()


def workspace(root, tool, std):
    for folder in ("src/.git", "cache", "home", "local", "tmp"):
        (root / folder).mkdir(parents=True)
    src = root / "src"
    (src / "package.blood").write_bytes(b'Package { name: "app" }')
    (src / "lib.blood").write_bytes(
        b'namespace app\npub struct Record { pub label: str }\n'
        b'pub fn field(x: Record) -> str { x.label.clone() }\n')
    env = {k: v for k, v in os.environ.items() if k.upper() in
           ("SYSTEMROOT", "WINDIR", "SYSTEMDRIVE", "COMSPEC", "PATHEXT",
            "PROCESSOR_ARCHITECTURE", "NUMBER_OF_PROCESSORS")}
    env.update(PATH=env["SYSTEMROOT"] + r"\System32", BLOOD_CC=str(tool),
               LIB=str(tool.parent / "lib"), TEMP=str(root / "tmp"), TMP=str(root / "tmp"),
               USERPROFILE=str(root / "home"), LOCALAPPDATA=str(root / "local"),
               BLOOD_DB=str(root / "db"), BLOOD_CACHE_DIR=str(root / "cache"),
               BLOOD_STD_STORE=str(std), BLOOD_JOBS="4", BLOOD_THREADS="4")
    return src, env


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("upstream", "std", "previous", "sdk", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--pairs", type=int, default=12)
    parser.add_argument("--profile", action="store_true")
    args = parser.parse_args()
    if args.pairs not in range(3, 81, 3):
        parser.error("use a multiple of three from 3 to 78 for balanced order")
    variants = {"upstream": (args.upstream.resolve(), args.std.resolve())}
    for name, sdk in [("previous", args.previous.resolve()), ("current", args.sdk.resolve())]:
        variants[name] = (sdk / "bin/rabbitblood.exe", sdk / "share/blood/std-store")
    tool = args.sdk.resolve() / "bin/rabbit-toolchain/clang.exe"
    out = args.out.resolve()
    out.mkdir(parents=True)
    info = dict(clang=file_hash(tool), pairs=args.pairs, profile=args.profile, jobs=4, threads=4)
    for name, (exe, std) in variants.items():
        if not std.is_dir():
            raise ValueError(f"missing standard library for {name}")
        info[name] = dict(compiler=file_hash(exe), std={
            p.relative_to(std).as_posix(): file_hash(p) for p in std.rglob("*") if p.is_file()})
    (out / "inputs.json").write_text(json.dumps(info, indent=2), encoding="utf8")
    flags = ["--self-profile"] if args.profile else []
    commands = {"check": ["check"], "dev": ["build", "app.main", "--dev", "-o", "app.exe"],
                "release": ["build", "app.main", "--release", "--opt", "3", "-o", "app.exe"]}
    names = list(variants)
    with (out / "trials.jsonl").open("x", encoding="utf8") as log:
        for mode, command in commands.items():
            work = {k: workspace(out / mode / k, tool, std) for k, (_, std) in variants.items()}
            times = {}
            for i in range(args.pairs + 1):
                offset = i % len(names)
                for position, name in enumerate(names[offset:] + names[:offset]):
                    src, env = work[name]
                    expected = 10 + i
                    text = source(expected)
                    (src / "main.blood").write_bytes(text)
                    for kind in ("edit", "unchanged"):
                        result, elapsed = run([variants[name][0], *flags, *command], src, env)
                        row = dict(mode=mode, compiler=name, trial=i, position=position,
                                   kind=kind, ms=elapsed, input=digest(text), expected=expected)
                        output = result.stderr + result.stdout
                        (src.parent / f"{kind}-{i}.log").write_bytes(output)
                        if args.profile:
                            row["stages"] = {s.decode(): float(v) for s, v in re.findall(
                                rb"^([a-z_]+) +(\d+\.\d+) +[\d.]+ +\d+ ", output, re.M)}
                            if not row["stages"]:
                                raise ValueError("No stage rows in self-profile")
                        if mode != "check":
                            app = src / "app.exe"
                            start = time.perf_counter_ns()
                            r = subprocess.run([app], cwd=src, env=env, capture_output=True, timeout=15)
                            row["runtime"] = (time.perf_counter_ns() - start) / 1e6
                            if r.returncode != expected or r.stdout or r.stderr:
                                raise ValueError(f"incorrect program after {mode} {name} {i} {kind}")
                            row["exe"] = file_hash(app)
                            if kind == "edit":
                                original = row["exe"]
                            elif mode == "release" and original != row["exe"]:
                                raise ValueError("unchanged release binary differs")
                        print(json.dumps(row), file=log, flush=True)
                        if i:
                            times.setdefault((kind, name), []).append(elapsed)
            for key, values in sorted(times.items()):
                print(mode, *key, f"median={statistics.median(values):.2f} ms",
                      f"sd={statistics.stdev(values):.2f} ms", flush=True)


if __name__ == "__main__":
    main()
