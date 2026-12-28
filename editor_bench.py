"""Time full-text edits to a live Blood project. Use trusted local compilers."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import queue
import statistics
import subprocess
import threading
import time


def project(local=False, mixed=False):
    definitions = ["namespace app\n"]
    for i in range(160):
        definitions.append(f"pub struct Record{i} {{ pub reading: u64, pub name: str }}\n"
                           f"pub fn Record{i}.value(x: Record{i}) -> u64 {{ x.reading }}\n")
    definitions.append('pub fn makeRecord() -> Record159 { Record159 { name: "X", reading: 5 } }\n')
    peer = "".join(definitions)
    call = "let s = makeRecord(); s.value()" if local or mixed else "makeRecord().value()"
    param = "xs: Vec<u64>" if mixed else ""
    if mixed:
        call += " + xs.len()"
    edits = [f"namespace app\npub fn run{i}({param}) -> u64 {{ {call} + {i} }}\n"
             for i in range(10, 23)]
    return peer, edits


def read_frames(pipe, messages):
    try:
        while line := pipe.readline():
            header, length = line.split(b":", 1)
            if header.lower() != b"content-length" or pipe.readline() != b"\r\n":
                raise ValueError("Malformed LSP response")
            messages.put(json.loads(pipe.read(int(length))))
    finally:
        messages.put(None)


def measure(proc, folder, edits):
    uri = (folder / "main.blood").as_uri()
    messages = queue.Queue()
    reader = threading.Thread(target=read_frames, args=(proc.stdout, messages), daemon=True)
    reader.start()

    def send(method, params, request=None):
        msg = dict(jsonrpc="2.0", method=method, params=params)
        if request is not None:
            msg["id"] = request
        body = json.dumps(msg).encode()
        proc.stdin.write(f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
        proc.stdin.flush()

    def receive(request):
        deadline = time.monotonic() + 60
        while True:
            msg = messages.get(timeout=max(0, deadline - time.monotonic()))
            if msg is None or "error" in msg:
                raise RuntimeError(msg)
            if msg.get("method") == "textDocument/publishDiagnostics" and msg["params"]["diagnostics"]:
                raise ValueError(msg)
            if "id" in msg:
                if msg["id"] != request:
                    raise ValueError(msg)
                return msg["result"]

    send("initialize", dict(rootUri=folder.as_uri(), capabilities={}, processId=None), 1)
    receive(1)
    send("initialized", {})
    send("textDocument/didOpen", dict(textDocument=dict(uri=uri, version=1,
                                                       languageId="blood", text=edits[0])))
    samples = dict(changed=[], duplicate=[])
    version = 1
    for i, text in enumerate(edits[1:], 1):
        for kind, timings in samples.items():
            version += 1
            params = dict(textDocument=dict(uri=uri, version=version), contentChanges=[dict(text=text)])
            start = time.perf_counter_ns()
            send("textDocument/didChange", params)
            send("textDocument/documentSymbol", dict(textDocument=dict(uri=uri)), version)
            result = receive(version)
            elapsed = (time.perf_counter_ns() - start) / 1e6
            if len(result) != 1 or f"run{i + 10}" not in result[0]["name"]:
                raise ValueError(f"Wrong document version at {version}: {result}")
            if i > 2:
                timings.append(elapsed)
    send("shutdown", None, 100)
    receive(100)
    send("exit", None)
    if proc.wait(timeout=10):
        raise RuntimeError("Language server failed to shut down")
    reader.join(timeout=5)
    return samples


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("std", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--local", action="store_true", help="bind the factory result before the call")
    parser.add_argument("--mixed", action="store_true", help="combine workspace and Vec methods")
    args = parser.parse_args()
    compiler, std, root = (p.resolve() for p in (args.compiler, args.std, args.out))
    if not compiler.is_file() or not std.is_dir():
        parser.error("supply a compiler and its sealed standard library")
    root.mkdir(parents=True)
    folder = root / "src"
    (folder / ".git").mkdir(parents=True)
    (root / "cache").mkdir()
    peer, edits = project(args.local, args.mixed)
    (folder / "package.blood").write_bytes(b'Package { name: "app" }')
    (folder / "lib.blood").write_bytes(peer.encode())
    (folder / "main.blood").write_bytes(edits[0].encode())
    env = dict(os.environ, BLOOD_DB=str(root / "db"), BLOOD_CACHE_DIR=str(root / "cache"),
               BLOOD_STD_STORE=str(std), BLOOD_THREADS="4", BLOOD_JOBS="4")
    with (root / "stderr.log").open("wb") as err, subprocess.Popen(
            [compiler, "lsp"], cwd=folder, env=env, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=err) as proc:
        try:
            samples = measure(proc, folder, edits)
        finally:
            if proc.poll() is None:
                proc.kill()
    for kind, values in samples.items():
        print(kind, f"n={len(values)} median={statistics.median(values):.3f} ms")
    samples["sha"] = hashlib.sha256((peer + "".join(edits)).encode()).hexdigest()
    with compiler.open("rb") as stream:
        samples["binary"] = hashlib.file_digest(stream, "sha256").hexdigest()
    (root / "times.json").write_text(json.dumps(samples, indent=2), encoding="utf8")


if __name__ == "__main__":
    main()
