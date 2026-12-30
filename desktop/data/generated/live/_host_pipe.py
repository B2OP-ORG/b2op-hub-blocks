# Live mode in the desktop app: the host part of _live for CPython. The app
# starts this Python with two pipes for messages (stdout and stderr stay the
# program's): hub calls go to the app and wait for the answer, a reader thread
# takes the hub's state, button presses and hub messages, and callbacks run in
# threads, as on the hub.
#
# A message: u32 length of the rest, u8 type, u32 request number, u32 length of
# the JSON, the JSON, then raw bytes (a binary command and its answer). All
# little-endian. The C++ side is desktop/src/live/Bridge.cpp.

import json
import os
import struct
import sys
import threading
import time

PROJECT_ROOT = ""

# App → Python
START = 1
PATCH = 2
REPLY = 3
STOP = 4
# Python → app
READY = 64
CALL = 65
DONE = 66


class Stopped(Exception):
    """The program is asked to end while it waits for the hub."""


_in = -1
_out = -1
_write_lock = threading.Lock()
_lock = threading.Lock()
_pending = {}
_next = 0
_stop = threading.Event()
_started = threading.Event()
_start = {}
_t0 = time.monotonic()
_mirror = {
    "buttons": 0, "orientation": None, "battery": None, "motion": None, "remote": None,
    "ports": [{"known": False, "type": 0, "values": {}} for _ in range(6)],
}


def connect(fd_in, fd_out):
    """Start reading the app's messages (the pipes' descriptors)."""
    global _in, _out
    _in, _out = fd_in, fd_out
    threading.Thread(target=_reader, name="live-bridge", daemon=True).start()


def _send(kind, number, obj, raw=b""):
    j = json.dumps(obj, separators=(",", ":")).encode()
    body = struct.pack("<BII", kind, number, len(j)) + j + bytes(raw)
    data = struct.pack("<I", len(body)) + body
    with _write_lock:
        view = memoryview(data)
        while view:
            n = os.write(_out, view)
            view = view[n:]


def _read_exact(n):
    parts = []
    while n:
        b = os.read(_in, min(n, 1 << 16))
        if not b:
            return None
        parts.append(b)
        n -= len(b)
    return b"".join(parts)


def _reader():
    try:
        while True:
            head = _read_exact(4)
            if head is None:
                break
            body = _read_exact(struct.unpack("<I", head)[0])
            if body is None or len(body) < 9:
                break
            kind, number, size = struct.unpack_from("<BII", body)
            obj = json.loads(body[9:9 + size].decode()) if size else None
            _handle(kind, number, obj, body[9 + size:])
    except Exception:  # a broken pipe or message: as if the app had gone
        pass
    # The app is gone (or crashed): end, a moment after the polite request.
    _request_exit()
    time.sleep(1)
    os._exit(3)


def _live():
    return sys.modules.get("_live")


def _request_exit():
    live = _live()
    if live is not None:
        live.request_exit()
    else:
        _stop.set()


def _handle(kind, number, obj, raw):
    global _start, _t0, PROJECT_ROOT
    if kind == START:
        _start = obj
        PROJECT_ROOT = obj["root"]
        with _lock:
            _patch(obj.get("mirror") or {})
        _t0 = time.monotonic()
        _started.set()
    elif kind == PATCH:
        with _lock:
            _patch(obj)
        live = _live()
        if live is not None:
            if obj.get("presses"):
                live._on_presses(obj["presses"])
            for m in obj.get("net") or ():
                live._on_net(m["name"], m.get("value"), m.get("sender", ""))
    elif kind == REPLY:
        with _lock:
            waiting = _pending.pop(number, None)
        if waiting is not None:
            waiting[1] = (obj, raw)
            waiting[0].set()
    elif kind == STOP:
        _request_exit()


def _patch(p):
    m = _mirror
    for k in ("buttons", "orientation", "battery", "motion", "remote"):
        if k in p and (p[k] is not None or k == "buttons"):
            m[k] = p[k]
    if "ports" in p:  # a whole mirror (START)
        m["ports"] = [{"known": bool(x.get("known")), "type": int(x.get("type", 0)),
                       "values": {int(k): v for k, v in (x.get("values") or {}).items()}} for x in p["ports"]]
    for i, t in p.get("portTypes") or ():
        if 0 <= i < len(m["ports"]):
            port = m["ports"][i]
            if not port["known"] or port["type"] != t:
                port["values"] = {}
            port["known"] = True
            port["type"] = t
    for i, mode, values in p.get("portValues") or ():
        if 0 <= i < len(m["ports"]):
            m["ports"][i]["values"][int(mode)] = values


def ready():
    _send(READY, 0, {})


def wait_start():
    _started.wait()
    return _start


def done(error):
    """The program ended: "" for normally, else the exception line."""
    _send(DONE, 0, {"ok": not error, "error": error or ""})


# ── For _live ──────────────────────────────────────────────────────────────

def call(op, arg):
    """A hub call: "cmd" (bytes → bytes), "exec" (code), "eval" (expr → repr), "remote" (dict)."""
    global _next
    waiting = [threading.Event(), None]
    with _lock:
        _next += 1
        number = _next
        _pending[number] = waiting
    if op == "cmd":
        _send(CALL, number, {"op": op}, arg)
    else:
        _send(CALL, number, {"op": op, "arg": arg})
    while not waiting[0].wait(0.05):
        if _stop.is_set():
            with _lock:
                _pending.pop(number, None)
            raise Stopped()
    obj, raw = waiting[1]
    if not obj.get("ok"):
        raise Exception(obj.get("error") or "failed")
    if op == "cmd":
        return bytes(raw)
    if op == "eval":
        return str(obj.get("value", ""))
    return None


def sleep(ms):
    if ms > 0:
        _stop.wait(ms / 1000.0)
    else:
        time.sleep(0)


def fresh():
    """The reader thread keeps the mirror up to date: nothing to do."""


def now():
    return (time.monotonic() - _t0) * 1000.0


def wall_now():
    return time.time() * 1000.0


def fw_version():
    return str(_start.get("fwVersion", ""))


def port_list():
    return [(str(n), int(i)) for n, i in _start.get("ports", []) if int(i) < 6]


def _get(key):
    with _lock:
        v = _mirror[key]
        return list(v) if isinstance(v, list) else v


def buttons():
    return int(_get("buttons") or 0)


def battery():
    return _get("battery")


def orientation():
    return _get("orientation")


def motion():
    return _get("motion")


def port(i):
    with _lock:
        ports = _mirror["ports"]
        if i >= len(ports):
            return None
        return bool(ports[i]["known"]), int(ports[i]["type"])


def port_values(i, mode):
    with _lock:
        ports = _mirror["ports"]
        if i >= len(ports):
            return None
        v = ports[i]["values"].get(int(mode))
        return list(v) if v is not None else None


def remote_controls():
    with _lock:
        r = _mirror["remote"]
        return [dict(c) for c in r] if r is not None else []


class _Task:
    def __init__(self, thread):
        self._thread = thread

    def done(self):
        return not self._thread.is_alive()


def start(fn):
    t = threading.Thread(target=fn, name="live-callback", daemon=True)
    t.start()
    return _Task(t)


def stopping():
    """The program is asked to end: wake whatever waits."""
    _stop.set()
