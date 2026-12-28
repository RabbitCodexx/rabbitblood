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
        "pub trait Tag { fn tag(x: Self) -> u64 }\n"
        "impl Tag for Station { fn tag(x: Station) -> u64 { x.latitude } }\n"
        'pub fn station() -> Station { Station { label: "a", latitude: 3, secret: "b" } }\n'
        "pub fn identity<T>(move x: T) -> T { move x }\n"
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

    def ask(request, body, method="completion", **extra):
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
        send("textDocument/" + method, dict(textDocument=dict(uri=uri), position=pos, **extra), request)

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
    ask(11, "fn check() { identity(station()).la| }")
    ask(12, "fn check<T: Tag>(s: T) { s.ta| }")
    ask(13, "fn check(xs: Vec<Station>) { xs[0].ta| }")
    ask(14, "fn check() { station().| }")
    calls = "pub fn check() -> u64 { sample|Temp() + sampleTemp() } // sampleTemp"
    ask(15, calls, "references", context=dict(includeDeclaration=True))
    ask(16, calls, "references", context=dict(includeDeclaration=False))
    ask(17, calls, "rename", newName="readTemp")
    ask(18, calls, "rename", newName="station")
    ask(19, calls, "rename", newName="fn")
    ask(20, "pub fn check(x: u64) -> u64 { x| + x }", "rename", newName="value")
    shadow = "pub fn check(x: u64) -> u64 { let x = x + 1; x| }"
    ask(21, shadow, "rename", newName="other")
    ask(22, shadow, "references", context=dict(includeDeclaration=True))
    ask(23, calls.replace("u64", "str"), "rename", newName="readTemp")
    send("textDocument/didOpen", dict(textDocument=dict(uri=peer.as_uri(), languageId="blood",
         version=8, text=lib.replace("sampleTemp", "tempDraft"))))
    ask(24, calls.replace("sample|Temp", "temp|Draft").replace("sampleTemp", "tempDraft"),
        "rename", newName="readTemp")
    ask(25, "fn check() { (station()).la| }")
    ask(26, "pub fn check(x: u64) -> u64 { x |+ 3 }", "hover")
    ask(27, "pub fn check() -> bool { tr|ue }", "hover")
    ask(28, 'pub fn check() -> str { "he|llo" }', "hover")
    ask(29, "fn check(a: Station, b: Station, flag: bool) { (if flag { a } else { b }).la| }")
    ask(30, "fn check(xs: Vec<Station>) { for x in xs { x.la| } }")
    ask(31, "fn check<T: Tag>(x: T) { x.| }")
    send("textDocument/rename", dict(textDocument=dict(uri=uri),
         position=dict(line=999, character=0), newName="other"), 32)
    ask(33, "fn check(x: Station) -> u64 { x.lati|tude }", "rename", newName="lat")
    ask(34, "fn check(xs: Vec<Station>) -> u64 { x|s[0].latitude }", "hover")
    ask(35, "fn check(x: u64) -> u64 { let |n = x + 1; n }", "hover")
    ask(36, "fn check(x: u64) -> u64 { let n = if x > 3 { x } else { 2 }; |n }", "hover")
    ask(37, "fn check() -> u64 { let s = station(); |s.latitude }", "hover")
    ask(38, "fn check(xs: Vec<Station>) -> u64 { let s = xs[0]; |s.latitude }", "hover")
    ask(39, "fn check(x: u64) -> u64 { x| + 1 }\nfn other(x: u64) -> u64 { x }",
        "rename", newName="value")
    ask(40, "fn check(x: Station) -> u64 { x.lati|tude }", "rename", newName="label")
    item = "pub struct Item { pub count: u64 }\n"
    ask(41, item + "fn check(count: u64) -> u64 { Item { count }.co|unt }", "rename", newName="qty")
    ask(42, item + "fn check() -> u64 { Item { co|unt: 4 }.count }", "rename", newName="qty")
    ask(43, item + "fn check() -> It|em { Item { count: 4 } }", "rename", newName="Row")
    ask(44, "pub enum Mode { Hot, Cold }\nfn check() -> Mo|de { Mode.Hot }", "rename", newName="Level")
    ask(45, "pub const NUMBER: u64 = 1\nfn check() -> u64 { NUM|BER }", "rename", newName="NORTH")
    ask(46, "fn check<T: Ta|g>(s: T) -> u64 { s.tag() }", "rename", newName="Label")
    ask(47, item + "fn check() -> u64 { Item { co|unt: 4 }.count }", "references",
        context=dict(includeDeclaration=True))
    ask(48, "fn check(x: Station) -> str { x.desc|ribe() }", "definition")
    ask(49, "fn check(x: Station, xs: Vec<u64>) -> u64 { let _ = x.describe(); xs.le|n() }",
        "hover")
    send("textDocument/didChange", dict(textDocument=dict(uri=peer.as_uri(), version=9),
         contentChanges=[dict(text=lib.replace("Station.describe", "Station.caption"))]))
    ask(50, "fn check(x: Station) -> str { x.desc|ribe() }", "definition")
    ask(51, "fn check(x: Station) -> str { x.cap|tion() }", "definition")
    send("textDocument/didClose", dict(textDocument=dict(uri=peer.as_uri())))
    ask(52, "fn check(x: Station) -> str { x.desc|ribe() }", "definition")
    ask(53, item + "fn check(co|unt: u64) -> u64 { Item { count }.count }",
        "rename", newName="qty")
    ask(54, item + "fn check(count: u64) -> u64 { Item { count }.co|unt }", "references",
        context=dict(includeDeclaration=True))
    ask(55, item + "pub struct Other { pub count: u64 }\n"
        "fn check(x: Item, y: Other) -> u64 { x.co|unt + y.count }", "rename", newName="qty")
    ask(56, "fn check(xs: Vec<u64>) -> u64 { let |v = xs[0]; v }", "hover")
    ask(57, "fn check<T>(xs: Vec<T>) { let |v = xs[0]; let _ = v }", "hover")
    ask(58, "fn check(n: u64) -> u64 { let |v = { n + 1 }; v }", "hover")
    ask(59, "fn check(xs: Vec<u64>) -> bool { let v = xs[0]; let |v = v > 1; v }", "hover")
    ask(60, "fn check(xs: Vec<u64>) -> bool { let |v = xs[0]; let v = v > 1; v }", "hover")
    ask(61, "fn check() -> str { station().desc|ribe() }", "definition")
    ask(62, item + "fn check(count: u64, qty: u64) -> u64 { Item { count }.co|unt + qty }",
        "rename", newName="qty")
    ask(63, "fn check(xs: Vec<u64>) -> str { let s = station(); |s.describe() }", "hover")
    ask(64, "fn check(xs: Vec<u64>) -> str { let |s = station(); s.describe() }", "hover")
    ask(65, "fn check() -> str { let s = station(); s.desc|ribe() }", "definition")
    ask(66, "fn check(xs: Vec<u64>) -> u64 { let s = station(); let _ = s.describe(); xs.le|n() }",
        "hover")
    ask(67, "fn check(xs: Vec<u64>) -> bool { let _ = xs.len(); xs.is_em|pty_linear() }", "hover")
    ask(68, "fn check(xs: Vec<u64>) -> str { let _ = xs.len(); station().desc|ribe() }", "definition")
    ask(69, "fn check(xs: Vec<u64>) -> u64 { xs.missing_na|me() }", "definition")
    ask(70, "fn check(xs: Vec<u64>) -> u64 { xs.len() + xs.le|n() }", "hover")
    send("shutdown", {}, 71)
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
            if msg["id"] in {18, 19, 21, 23, 32, 40, 62}:
                assert msg["error"]["code"] == -32602 and msg["id"] not in replies, msg
                replies[msg["id"]] = None
                continue
            if "error" in msg or msg["id"] in replies:
                raise ValueError(msg)
            replies[msg["id"]] = msg["result"]
    assert set(replies) == set(range(1, 72))
    assert replies[1]["capabilities"]["referencesProvider"]
    assert replies[1]["capabilities"]["renameProvider"]
    assert replies[1]["capabilities"]["completionProvider"]["triggerCharacters"] == ["."]
    assert replies[2]["uri"].lower() == peer.as_uri().lower()
    col = lib.splitlines()[1].index("latitude")
    assert replies[2]["range"] == dict(start=dict(line=1, character=col),
                                      end=dict(line=1, character=col + 8))
    assert "latitude: u64" in replies[3]["contents"]["value"]
    assert {i["detail"] for i in replies[4]} == {"latitude: u64", "label: str"}
    members = ["describe", "label", "latitude", "tag"]
    for idx, expected in [(4, ["label", "latitude"]), (5, members),
                          (6, ["sampleTemp"]), (7, []), (8, []), (9, ["localName"]), (10, ["label"]),
                          (11, ["label", "latitude"]), (12, ["tag"]), (13, ["tag"]),
                          (14, members), (25, ["label", "latitude"]), (29, ["label", "latitude"]),
                          (30, ["label", "latitude"]), (31, ["tag"])]:
        assert sorted(i["label"] for i in replies[idx]) == expected, (idx, replies[idx])
    assert len(replies[15]) == 3 and len(replies[16]) == 2 and len(replies[22]) == 2
    assert all(r["uri"] == uri for r in replies[16])
    for request, peer_version in [(17, None), (24, 8)]:
        changes = replies[request]["documentChanges"]
        assert len(changes) == 2
        indexed = {c["textDocument"]["uri"].lower(): c for c in changes}
        for path, version, count in [(peer, peer_version, 1), (main, request, 2)]:
            change = indexed[path.as_uri().lower()]
            assert change["textDocument"]["version"] == version
            assert len(change["edits"]) == count
            assert all(e["newText"] == "readTemp" for e in change["edits"])
    assert len(replies[20]["documentChanges"][0]["edits"]) == 3
    for request, counts in [(33, [1, 3]), (39, [2]), (42, [3]), (43, [3]),
                            (44, [3]), (45, [2]), (46, [1, 2])]:
        assert sorted(len(c["edits"]) for c in replies[request]["documentChanges"]) == counts, request
    for request, replacements in [(41, ["qty", "qty: count", "qty"]),
                                  (53, ["qty", "count: qty"]), (55, ["qty", "qty"])]:
        changes = replies[request]["documentChanges"]
        assert len(changes) == 1 and changes[0]["textDocument"]["version"] == request
        assert [e["newText"] for e in changes[0]["edits"]] == replacements, changes
    assert len(replies[47]) == len(replies[54]) == 3
    for request in [48, 51, 52, 61, 65]:
        assert replies[request]["uri"].lower() == peer.as_uri().lower()
        assert replies[request]["range"]["start"]["line"] == 3
    assert "is_empty_linear" in replies[67]["contents"]["value"]
    assert replies[68] == replies[65]
    assert not replies[69]
    assert "len" in replies[70]["contents"]["value"]
    assert "len" in replies[66]["contents"]["value"]
    assert "len" in replies[49]["contents"]["value"]
    assert replies[50] is None
    for request, spelling in [(34, "Vec<Station>"), (35, "u64"), (36, "u64"),
                              (37, "Station"), (38, "Station"), (63, "Station"), (64, "Station")]:
        assert spelling in replies[request]["contents"]["value"], (request, replies[request])
    for request, spelling in [(26, "u64"), (27, "bool"), (28, "str"), (56, "u64"),
                              (57, "T"), (58, "u64"), (59, "bool"), (60, "u64")]:
        assert f"\n{spelling}\n" in replies[request]["contents"]["value"]
    assert peer.read_bytes() == lib.encode() and main.read_bytes() == b"namespace app\n"
    print("SDK editor checks passed including expressions, traits, references and versioned renames")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Run editor checks with Python assertions enabled")
    with tempfile.TemporaryDirectory(prefix="RabbitBlood editor ") as tmp:
        exercise(Path(sys.argv[1]).resolve() / "bin" / "rabbitblood.exe", Path(tmp))
