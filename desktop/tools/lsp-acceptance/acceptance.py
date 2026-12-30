#!/usr/bin/env python3
"""Acceptance test for Python language servers against the hub's stubs.

Builds a workspace from src/lsp/stubs/files the way the desktop app does,
starts a server over stdio and checks completion, stub routing, hover,
signature help, imports between project files (also unsaved ones), false
errors in the bundled examples, latency and memory.

    acceptance.py ty [--exe PATH]
    acceptance.py pyright            (reference: node_modules/.bin/pyright-langserver)

Exit code 0 when every check passes. Development tool only, not shipped.
"""

from __future__ import annotations

import argparse
import json
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
STUBS = ROOT / "src/lsp/stubs/files"
EXAMPLES = ROOT / "public/examples"

# ── Workspace ────────────────────────────────────────────────────────────────

SKIP_TYPINGS = {"stdlib", "stubs", "LICENSE.md", "README.md", "pyproject.toml"}


def build_ty_layout(cache: Path) -> dict:
    """Custom typeshed + extra search path for ty.

    ty never lets a search path shadow a module CPython compiles in (time,
    math, gc, …), so MicroPython's root-level stubs go into the custom
    typeshed's stdlib/ with a VERSIONS line each. The firmware's own stubs
    (hub, lpf2, machine, …) form the extra search path, which wins over
    typeshed for every other module.
    """
    typeshed = cache / "typeshed"
    extra = cache / "extra"
    env = cache / "env"
    shutil.copytree(STUBS / "typings/stdlib", typeshed / "stdlib")
    shutil.copytree(STUBS / "typings/stubs", typeshed / "stubs")
    versions = (typeshed / "stdlib/VERSIONS").read_text()
    known = {line.split(":")[0].strip() for line in versions.splitlines() if ":" in line and not line.startswith("#")}
    added = []
    for p in sorted((STUBS / "typings").iterdir()):
        if p.name in SKIP_TYPINGS or p.name.endswith(".dist-info"):
            continue
        dst = typeshed / "stdlib" / p.name
        if p.is_dir():
            shutil.copytree(p, dst)
        else:
            shutil.copy(p, dst)
        mod = p.name.removesuffix(".pyi").removesuffix(".py")
        if mod not in known:
            added.append(f"{mod}: 3.0-")
    (typeshed / "stdlib/VERSIONS").write_text(versions.rstrip("\n") + "\n" + "\n".join(added) + "\n")
    extra.mkdir()
    for p in STUBS.iterdir():
        if p.name == "typings":
            continue
        (shutil.copytree if p.is_dir() else shutil.copy)(p, extra / p.name)
    # An empty "Python installation": keeps ty from using the PC's site-packages.
    (env / "lib/python3.10/site-packages").mkdir(parents=True)
    return {
        "environment": {
            "typeshed": str(typeshed),
            "extra-paths": [str(extra)],
            "python-version": "3.10",
            "python": str(env),
        },
        "rules": {"unused-type-ignore-comment": "ignore"},
    }


def build_pyright_layout(ws: Path) -> None:
    """The web app's layout (scripts/vite-pyright.ts routeStubFiles)."""
    shutil.copytree(STUBS / "typings/stdlib", ws / "typings/stdlib")
    shutil.copytree(STUBS / "typings/stubs", ws / "typings/stubs")
    (ws / "stubs").mkdir()
    for p in (STUBS / "typings").iterdir():
        if p.name in ("stdlib", "stubs"):
            continue
        (shutil.copytree if p.is_dir() else shutil.copy)(p, ws / "stubs" / p.name, **({"dirs_exist_ok": True} if p.is_dir() else {}))
    for p in STUBS.iterdir():
        if p.name == "typings":
            continue
        dst = ws / "stubs" / p.name
        if p.is_dir():
            shutil.copytree(p, dst, dirs_exist_ok=True)
        else:
            shutil.copy(p, dst)
    (ws / "pyrightconfig.json").write_text(json.dumps({
        "typeCheckingMode": "basic",
        "typeshedPath": "typings",
        "stubPath": "stubs",
        "exclude": ["typings", "stubs"],
        "pythonVersion": "3.10",
        "reportMissingModuleSource": "none",
    }))


# ── LSP client ───────────────────────────────────────────────────────────────


class Server:
    def __init__(self, cmd: list[str], cwd: Path, settings: dict):
        self.proc = subprocess.Popen(cmd, cwd=cwd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.settings = settings
        self.next_id = 0
        self.replies: dict[int, queue.Queue] = {}
        self.diagnostics: dict[str, list] = {}
        self.last_publish = 0.0
        self.diag_event = threading.Condition()
        self.lock = threading.Lock()
        threading.Thread(target=self._read, daemon=True).start()
        threading.Thread(target=self._drain_stderr, daemon=True).start()

    def _drain_stderr(self):
        for _ in self.proc.stderr:
            pass

    def _send(self, msg: dict):
        body = json.dumps(msg).encode()
        with self.lock:
            self.proc.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
            self.proc.stdin.flush()

    def _read(self):
        f = self.proc.stdout
        while True:
            length = 0
            while True:
                line = f.readline()
                if not line:
                    return
                line = line.strip()
                if not line:
                    break
                k, _, v = line.decode().partition(":")
                if k.lower() == "content-length":
                    length = int(v)
            msg = json.loads(f.read(length))
            if "id" in msg and "method" in msg:
                self._answer(msg)
            elif "id" in msg:
                q = self.replies.pop(msg["id"], None)
                if q:
                    q.put(msg)
            elif msg.get("method") == "textDocument/publishDiagnostics":
                with self.diag_event:
                    self.last_publish = time.time()
                    self.diagnostics[msg["params"]["uri"]] = msg["params"]["diagnostics"]
                    self.diag_event.notify_all()

    def _answer(self, msg: dict):
        method = msg["method"]
        result = None
        if method == "workspace/configuration":
            result = [self.settings.get(item.get("section", ""), None) for item in msg["params"]["items"]]
        self._send({"jsonrpc": "2.0", "id": msg["id"], "result": result})

    def request(self, method: str, params: dict, timeout: float = 30) -> object:
        self.next_id += 1
        q: queue.Queue = queue.Queue()
        self.replies[self.next_id] = q
        self._send({"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params})
        msg = q.get(timeout=timeout)
        if "error" in msg:
            raise RuntimeError(f"{method}: {msg['error']}")
        return msg.get("result")

    def notify(self, method: str, params: dict):
        self._send({"jsonrpc": "2.0", "method": method, "params": params})

    def wait_diagnostics(self, uri: str, timeout: float = 20) -> list | None:
        end = time.time() + timeout
        with self.diag_event:
            while uri not in self.diagnostics:
                left = end - time.time()
                if left <= 0:
                    return None
                self.diag_event.wait(left)
            return self.diagnostics[uri]

    def settle(self, quiet: float = 1.5, timeout: float = 30):
        """Waits until no diagnostics have arrived for `quiet` seconds."""
        end = time.time() + timeout
        start = time.time()
        while time.time() < end:
            time.sleep(0.1)
            if time.time() - max(self.last_publish, start) >= quiet:
                return

    def peak_rss_mb(self) -> float:
        try:
            for line in Path(f"/proc/{self.proc.pid}/status").read_text().splitlines():
                if line.startswith("VmHWM:"):
                    return int(line.split()[1]) / 1024
        except OSError:
            pass
        return -1

    def close(self):
        try:
            self.request("shutdown", {}, timeout=5)
            self.notify("exit", {})
            self.proc.wait(timeout=5)
        except Exception:
            self.proc.kill()


CAPS = {
    "textDocument": {
        "synchronization": {"didSave": True},
        "completion": {"completionItem": {"snippetSupport": False, "documentationFormat": ["markdown", "plaintext"]}},
        "hover": {"contentFormat": ["markdown", "plaintext"]},
        "signatureHelp": {"signatureInformation": {"documentationFormat": ["markdown", "plaintext"], "parameterInformation": {"labelOffsetSupport": True}, "activeParameterSupport": True}},
        "definition": {"linkSupport": False},
        "publishDiagnostics": {"relatedInformation": True},
        "semanticTokens": {"requests": {"full": True}, "tokenTypes": [], "tokenModifiers": [], "formats": ["relative"]},
    },
    "workspace": {"configuration": True, "workspaceFolders": True, "didChangeWatchedFiles": {"dynamicRegistration": True, "relativePatternSupport": True}},
    "general": {"positionEncodings": ["utf-16"]},
}

# ── Test project ─────────────────────────────────────────────────────────────

MAIN = '''import hub
import time
import micropython
import machine
import lvgl as lv
from lpf2 import devices
from helper import helper_fn
from draft import draft_fn

motor = hub.ports.A.device(devices.encoder_motor)
motor.startPower(50)
hub.lcd.backlight(10)
time.sleep_ms(10)
X = micropython.const(3)
pin = machine.Pin(2)
scr = lv.screen_active()
hub.buttons.on("center", None)
helper_fn()
draft_fn()
'''

HELPER = '''def helper_fn() -> int:
    """Helper in another file."""
    return 1
'''

DRAFT = '''def draft_fn() -> str:
    """Only in the editor, never saved."""
    return "x"
'''


def pos(text: str, needle: str, after: str = "") -> dict:
    """Position just after `after` inside the first occurrence of `needle`."""
    i = text.index(needle) + (len(after) if after else 0)
    line = text.count("\n", 0, i)
    col = i - (text.rfind("\n", 0, i) + 1)
    return {"line": line, "character": col}


def labels(result) -> set[str]:
    items = result.get("items", []) if isinstance(result, dict) else (result or [])
    return {it["label"].split("(")[0].strip() for it in items}


def hover_text(result) -> str:
    if not result:
        return ""
    c = result["contents"]
    if isinstance(c, dict):
        return c.get("value", "")
    if isinstance(c, list):
        return "\n".join(x if isinstance(x, str) else x.get("value", "") for x in c)
    return c


def def_paths(result) -> list[str]:
    if not result:
        return []
    if isinstance(result, dict):
        result = [result]
    return [r.get("uri", r.get("targetUri", "")) for r in result]


# Errors in the examples that Pyright reports as well: real mistakes in the examples or stubs.
REAL_ISSUES = {"battery_status:45", "expander_replug:34", "lcd_buttons:40", "lcd_buttons:41"}

# ── Checks ───────────────────────────────────────────────────────────────────


class Report:
    def __init__(self):
        self.rows: list[tuple[str, bool, str]] = []

    def check(self, name: str, ok: bool, detail: str = ""):
        self.rows.append((name, ok, detail))
        print(f"{'PASS' if ok else 'FAIL'}  {name}" + (f"  — {detail}" if detail else ""), flush=True)

    @property
    def ok(self) -> bool:
        return all(r[1] for r in self.rows)


def run(kind: str, exe: str | None) -> int:
    tmp = Path(tempfile.mkdtemp(prefix=f"lsp-acc-{kind}-"))
    proj = tmp / "project"
    proj.mkdir()
    (proj / "main.py").write_text(MAIN)
    (proj / "helper.py").write_text(HELPER)
    # Each example in its own project folder, like a real project.
    ex_root = tmp / "examples"
    for e in sorted(EXAMPLES.glob("*.py")):
        d = ex_root / e.stem
        d.mkdir(parents=True)
        shutil.copy(e, d / "main.py")

    if kind == "ty":
        ty_conf = build_ty_layout(tmp / "cache")
        settings = {"ty": {"configuration": ty_conf, "diagnosticMode": "openFilesOnly"}}
        cmd = [exe or "ty", "server"]
        root = proj
        init_opts = {"settings": settings["ty"]}
    else:
        build_pyright_layout(tmp)
        shutil.move(proj, tmp / "ws_project")
        proj = tmp / "ws_project"
        for e in ex_root.iterdir():
            pass
        settings = {"python": {}, "python.analysis": {}, "basedpyright": {}, "basedpyright.analysis": {}}
        cmd = [exe or str(ROOT / "node_modules/.bin/pyright-langserver"), "--stdio"]
        root = tmp
        init_opts = {}

    rep = Report()
    t0 = time.time()
    srv = Server(cmd, root, settings)
    srv.request("initialize", {
        "processId": os.getpid(),
        "rootUri": root.as_uri(),
        "workspaceFolders": [{"uri": root.as_uri(), "name": "project"}],
        "capabilities": CAPS,
        "initializationOptions": init_opts,
    })
    srv.notify("initialized", {})
    srv.notify("workspace/didChangeConfiguration", {"settings": settings})

    main_uri = (proj / "main.py").as_uri()
    draft_uri = (proj / "draft.py").as_uri()  # open in the editor, not on disk
    srv.notify("textDocument/didOpen", {"textDocument": {"uri": main_uri, "languageId": "python", "version": 1, "text": MAIN}})
    doc = {"textDocument": {"uri": main_uri}}

    version = [1]

    def complete_typed(tail: str) -> tuple[set[str], float]:
        """Completion at the end of `tail` typed below the program, like in the editor."""
        version[0] += 1
        text = MAIN + tail
        srv.notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": version[0]}, "contentChanges": [{"text": text}]})
        p = {"line": text.count("\n"), "character": len(text) - text.rfind("\n") - 1}
        t = time.time()
        got = labels(srv.request("textDocument/completion", {**doc, "position": p, "context": {"triggerKind": 2, "triggerCharacter": "."}}))
        return got, 1000 * (time.time() - t)

    # 1. Completion.
    cases = [
        ("hub.", {"ports", "lcd", "buttons", "audio", "imu"}),
        ("hub.ports.A.", {"device"}),
        ("lv.", {"screen_active", "label", "obj", "color_hex"}),
        ("time.", {"sleep_ms", "ticks_ms", "ticks_diff"}),
        ("motor.", {"startPower"}),  # typed device handle
    ]
    for tail, want in cases:
        got, ms = complete_typed(tail)
        miss = want - got
        rep.check(f"completion after {tail}", not miss, f"missing {sorted(miss)}" if miss else f"{len(got)} items, {ms:.0f} ms")
    version[0] += 1
    srv.notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": version[0]}, "contentChanges": [{"text": MAIN}]})

    # 2. MicroPython stubs, not CPython's.
    for name, needle, after, want in [
        ("time.sleep_ms", "time.sleep_ms", "time.s", "time.pyi"),
        ("micropython.const", "micropython.const", "micropython.c", "micropython.pyi"),
        ("machine.Pin", "machine.Pin", "machine.P", "machine.pyi"),
    ]:
        paths = def_paths(srv.request("textDocument/definition", {**doc, "position": pos(MAIN, needle, after)}))
        ok = any(p.endswith(want) and "/typeshed-fallback/" not in p for p in paths) and all(str(STUBS) not in p for p in paths)
        rep.check(f"{name} resolves to MicroPython stub", ok, ", ".join(Path(p).name for p in paths) or "no definition")

    # 3. Hover.
    h = hover_text(srv.request("textDocument/hover", {**doc, "position": pos(MAIN, "hub.lcd.backlight", "hub.lcd.back")}))
    rep.check("hover shows signature + docstring", "duty" in h and len(h.split("\n")) > 2, h.replace("\n", " ⏎ ")[:120])

    # 4. Signature help on an overloaded function.
    sh = srv.request("textDocument/signatureHelp", {**doc, "position": pos(MAIN, 'hub.buttons.on("center", None)', 'hub.buttons.on("center", ')})
    sigs = (sh or {}).get("signatures", [])
    rep.check("signature help on overloads", len(sigs) >= 2, f"{len(sigs)} signatures: " + " | ".join(s["label"] for s in sigs)[:160])

    # 5. Imports between project files.
    d1 = def_paths(srv.request("textDocument/definition", {**doc, "position": pos(MAIN, "helper_fn()", "helper")}))
    rep.check("import of saved project file", any(p.endswith("helper.py") for p in d1), ", ".join(d1))
    d2 = def_paths(srv.request("textDocument/definition", {**doc, "position": pos(MAIN, "draft_fn()", "draft")}))
    rep.check("missing module reported", not any(p.endswith("draft.py") for p in d2))
    # A new file: the desktop app saves it within a second, announces it, and only then
    # opens it in the server. (ty never notices a file that was opened before it existed.)
    (proj / "draft.py").write_text(DRAFT)
    srv.notify("workspace/didChangeWatchedFiles", {"changes": [{"uri": draft_uri, "type": 1}]})
    srv.notify("textDocument/didOpen", {"textDocument": {"uri": draft_uri, "languageId": "python", "version": 1, "text": DRAFT}})
    version[0] += 1
    srv.notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": version[0]}, "contentChanges": [{"text": MAIN}]})
    srv.settle()
    d2 = def_paths(srv.request("textDocument/definition", {**doc, "position": pos(MAIN, "draft_fn()", "draft")}))
    rep.check("import of a file saved after start", any(p.endswith("draft.py") for p in d2), ", ".join(d2))
    diags = srv.diagnostics.get(main_uri)
    if diags is None:
        rep.check("diagnostics for main.py", False, "none published")
    else:
        rep.check("no errors in test program", not diags, "; ".join(f"{d['range']['start']['line'] + 1}: {d['message']}" for d in diags)[:300])

    # Unsaved changes of a saved file are seen by the files importing it.
    helper_uri = (proj / "helper.py").as_uri()
    srv.notify("textDocument/didOpen", {"textDocument": {"uri": helper_uri, "languageId": "python", "version": 1, "text": HELPER + "\ndef fresh_fn() -> None: ...\n"}})
    got, _ = complete_typed("import helper\nhelper.")
    rep.check("unsaved change in another open file", "fresh_fn" in got, "" if "fresh_fn" in got else f"got {sorted(got)[:8]}")

    # 7. Latency for lv. after warm-up.
    times = [complete_typed("lv.")[1] for _ in range(5)]
    rep.check("completion after lv. under 300 ms (warm)", max(times[1:]) < 300, " ".join(f"{t:.0f}" for t in times) + " ms")
    srv.close()

    # 6. Examples: one server per run, every example opened in its folder.
    ex_diag: dict[str, list] = {}
    for d in sorted(ex_root.iterdir()):
        if kind == "pyright":
            target = tmp / "ex" / d.name
            shutil.copytree(d, target)
            d = target
    ex_dirs = sorted((tmp / "ex").iterdir()) if kind == "pyright" else sorted(ex_root.iterdir())
    root2 = tmp if kind == "pyright" else ex_root
    srv = Server(cmd, root2, settings)
    srv.request("initialize", {"processId": os.getpid(), "rootUri": root2.as_uri(), "capabilities": CAPS, "initializationOptions": init_opts,
                               "workspaceFolders": [{"uri": root2.as_uri(), "name": "examples"}]})
    srv.notify("initialized", {})
    srv.notify("workspace/didChangeConfiguration", {"settings": settings})
    for d in ex_dirs:
        uri = (d / "main.py").as_uri()
        srv.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "python", "version": 1, "text": (d / "main.py").read_text()}})
    srv.settle(quiet=3)
    for d in ex_dirs:
        ds = srv.diagnostics.get((d / "main.py").as_uri(), [])
        errs = [x for x in ds if x.get("severity", 1) <= 2]
        if errs:
            ex_diag[d.name] = errs
    peak = srv.peak_rss_mb()
    srv.close()
    false = []
    for name, errs in ex_diag.items():
        for e in errs:
            where = f"{name}:{e['range']['start']['line'] + 1}"
            known = where in REAL_ISSUES
            if not known:
                false.append(where)
            print(f"      {'real ' if known else 'FALSE'} {where}: [{e.get('code', '')}] {e['message'].splitlines()[0]}")
    rep.check("no false errors in bundled examples", not false, ", ".join(false))
    rep.check("peak memory under 500 MB", 0 < peak < 500, f"{peak:.0f} MB")
    print(f"total {time.time() - t0:.1f} s")
    shutil.rmtree(tmp, ignore_errors=True)
    return 0 if rep.ok else 1


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("server", choices=["ty", "pyright"])
    ap.add_argument("--exe")
    a = ap.parse_args()
    return run(a.server, a.exe)


if __name__ == "__main__":
    sys.exit(main())
