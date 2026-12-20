"""Integration check for ordinary editor operations: python tests/lsp_smoke.py /path/to/thc."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def message(method, params=None, request_id=None):
    value = {"jsonrpc": "2.0", "method": method}
    if params is not None:
        value["params"] = params
    if request_id is not None:
        value["id"] = request_id
    body = json.dumps(value, ensure_ascii=False).encode()
    return f"Content-Length: {len(body)}\r\n\r\n".encode() + body


def responses(stream):
    while stream:
        headers, rest = stream.split(b"\r\n\r\n", 1)
        size = int(headers.removeprefix(b"Content-Length: "))
        yield json.loads(rest[:size])
        stream = rest[size:]


def main():
    exe = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory(prefix="thorne lsp ") as folder:
        root = Path(folder)
        (root / "helper module.th").write_text("func helper() int { return 7; }\n")
        uri = (root / "my file.th").as_uri()
        td = {"uri": uri}
        first = 'load "helper module.th";\nfunc pebble() int { return helper(); }\n'
        # Three non-ASCII characters before a plain semantic diagnostic.
        bad = 'func f() int { let str s = "雪🌲é"; return missing; }'
        document = {"uri": uri, "languageId": "thorne", "version": 1, "text": first}
        packets = [
            message("initialize", {"capabilities": {}}, 1),
            message("initialized", {}),
            message("textDocument/didOpen", {"textDocument": document}),
            message("textDocument/completion", {"textDocument": td, "position": {"line": 1, "character": 0}}, 2),
            message("textDocument/didChange", {"textDocument": {**td, "version": 2}, "contentChanges": [{"text": bad}]}),
            message("textDocument/didClose", {"textDocument": td}),
            message("textDocument/completion", {"textDocument": td, "position": {"line": 0, "character": 0}}, 3),
            message("shutdown", request_id=4), message("exit"),
        ]
        run = subprocess.run([exe, "--lsp"], input=b"".join(packets), capture_output=True,
                             cwd=root.parent, timeout=15, check=True)
    records = list(responses(run.stdout))
    answers = {r["id"]: r["result"] for r in records if "id" in r}
    diagnostics = [r["params"]["diagnostics"] for r in records
                   if r.get("method") == "textDocument/publishDiagnostics"]
    assert answers[1]["capabilities"].get("positionEncoding", "utf-16") == "utf-16"
    assert {"pebble", "helper"} <= {s["label"] for s in answers[2]}
    assert "pebble" not in {s["label"] for s in answers[3]}
    assert len(diagnostics) == 3 and not diagnostics[0] and not diagnostics[2], diagnostics
    pos = len(bad.split("missing")[0].encode("utf-16-le")) // 2
    assert any(d["range"]["start"] == {"line": 0, "character": pos} for d in diagnostics[1]), diagnostics[1]
    assert answers[4] is None


if __name__ == "__main__":
    main()
