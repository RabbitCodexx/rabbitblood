"""Check the packaged language server against a real two-file project."""
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def exercise(exe, root):
    source = root / "src"
    source.mkdir()
    (source / ".git").mkdir()
    (source / "package.blood").write_text('Package { name: "app" }')
    peer = source / "readings.blood"
    lib = (
        "namespace app\n"
        "pub struct Station { pub label: str, pub latitude: u64, priv secret: str }\n"
        "pub struct Reading<T> { pub station: T }\n"
        "pub fn Station.describe(s: Station) -> str { s.label.clone() }\n"
        "pub fn Station.create(n: u64) -> u64 { n }\n"
        "pub fn sampleTemp() -> u64 { 1 }\n"
        "priv fn sampleHidden() -> u64 { 2 }\n"
    )
    peer.write_bytes(lib.encode())
    main = source / "main.blood"
    uri = main.as_uri()
    main.write_bytes(b"namespace app\n")
    frames = bytearray()

    def send(method, params, request=None):
        msg = dict(jsonrpc="2.0", method=method, params=params)
        if request is not None:
            msg["id"] = request
        data = json.dumps(msg).encode()
        frames.extend(f"Content-Length: {len(data)}\r\n\r\n".encode() + data)

    def ask(request, body, method="completion"):
        before, after = ("namespace app\n" + body + "\n").split("|")
        pos = dict(line=before.count("\n"),
                   character=len(before.split("\n")[-1].encode("utf-16-le")) // 2)
        doc = dict(uri=uri, version=request)
        if request == 2:
            doc.update(languageId="blood", text=before + after)
            send("textDocument/didOpen", dict(textDocument=doc))
        else:
            send("textDocument/didChange", dict(textDocument=doc,
                 contentChanges=[dict(text=before + after)]))
        send("textDocument/" + method, dict(textDocument=dict(uri=uri), position=pos), request)

    send("initialize", dict(rootUri=source.as_uri(), capabilities={}), 1)
    send("initialized", {})
    ask(2, "fn check(r: Reading<Station>) -> u64 { r.station.lati|tude }", "definition")
    ask(3, "fn check(s: Station) -> u64 { s.lati|tude }", "hover")
    ask(4, 'fn check(s: Station) { let note = "\U0001f327"; s.la| }')
    ask(5, "fn check(r: Reading<Station>) { r.station.| }")
    ask(6, "fn check() { sample| }")
    ask(7, "fn check<T>(s: T) { s.la| }")
    ask(8, "fn check(s: Station) { // s.la|\n }")
    send("textDocument/didOpen", dict(textDocument=dict(uri=peer.as_uri(), languageId="blood",
         version=1, text=lib.replace("label", "localName"))))
    ask(9, "fn check(s: Station) { s.lo| }")
    send("textDocument/didClose", dict(textDocument=dict(uri=peer.as_uri())))
    ask(10, "fn check(s: Station) { s.lab| }")
    send("shutdown", {}, 11)
    send("exit", {})

    env = {k: v for k, v in os.environ.items() if k.upper() in
           ("SYSTEMROOT", "WINDIR", "TEMP", "TMP", "SYSTEMDRIVE", "COMSPEC", "PATHEXT")}
    env.update(BLOOD_DB=str(root / "db"), BLOOD_CACHE_DIR=str(root / "cache"),
               PATH=env["SYSTEMROOT"] + r"\System32", BLOOD_JOBS="4")
    (root / "cache").mkdir()
    result = subprocess.run([exe, "lsp"], input=frames, capture_output=True, cwd=source,
                            env=env, timeout=120, check=True)
    wire = io.BytesIO(result.stdout)
    replies = {}
    while line := wire.readline():
        key, size = line.split(b":", 1)
        if key.lower() != b"content-length" or wire.readline() != b"\r\n":
            raise ValueError("Malformed language server frame")
        msg = json.loads(wire.read(int(size)))
        if "id" in msg:
            if "error" in msg or msg["id"] in replies:
                raise ValueError(msg)
            replies[msg["id"]] = msg["result"]
    assert set(replies) == set(range(1, 12))
    assert replies[1]["capabilities"]["completionProvider"]["triggerCharacters"] == ["."]
    assert replies[2]["uri"].lower() == peer.as_uri().lower()
    col = lib.splitlines()[1].index("latitude")
    assert replies[2]["range"] == dict(start=dict(line=1, character=col),
                                      end=dict(line=1, character=col + 8))
    assert "latitude: u64" in replies[3]["contents"]["value"]
    assert {i["detail"] for i in replies[4]} == {"latitude: u64", "label: str"}
    for idx, expected in [(4, ["label", "latitude"]), (5, ["describe", "label", "latitude"]),
                          (6, ["sampleTemp"]), (7, []), (8, []), (9, ["localName"]), (10, ["label"])]:
        assert sorted(i["label"] for i in replies[idx]) == expected, (idx, replies[idx])
    print("SDK editor checks passed including UTF-16, generic fields, visibility and draft edits")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Run editor checks with Python assertions enabled")
    with tempfile.TemporaryDirectory(prefix="RabbitBlood editor ") as tmp:
        exercise(Path(sys.argv[1]).resolve() / "bin" / "rabbitblood.exe", Path(tmp))
