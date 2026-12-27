# Live mode in the web app: the host part of _live for Pyodide. The program runs in a
# Web Worker; every hub call goes to the editor through the JS module `_b2op`.
#
# Blocking calls use JSPI (pyodide.ffi.run_sync): the Python stack is suspended
# until the editor answers. While it is suspended the JS event loop runs: the
# hub's state stream updates the mirror and button callbacks start (as asyncio
# tasks, which run_sync lets block too — like threads on the hub).
#
# Every host has the same names (see _host_pipe.py for the desktop app's).

import asyncio

import js
from pyodide.ffi import run_sync, to_js

import _b2op

PROJECT_ROOT = "/project/"


class Stopped(Exception):
    """Never raised here: a stop is seen at the next call (_live._check)."""


_last_yield = 0.0
# Freshness of mirror reads: yield to the event loop at least this often (ms).
_YIELD_MS = 10


def _wait(promise):
    global _last_yield
    try:
        return run_sync(promise)
    finally:
        _last_yield = _b2op.now()


def call(op, arg):
    """A hub call: "cmd" (bytes → bytes), "exec" (code), "eval" (expr → repr), "remote" (dict)."""
    if op == "cmd":
        r = _wait(_b2op.cmd(to_js(bytes(arg))))
        return bytes(r.to_py()) if r is not None else b""
    if op == "exec":
        _wait(_b2op.exec_(arg))
        return None
    if op == "eval":
        return str(_wait(_b2op.eval_(arg)))
    if op == "remote":
        _wait(_b2op.remote(to_js(arg, dict_converter=js.Object.fromEntries)))
        return None
    raise ValueError(op)


def sleep(ms):
    _wait(_b2op.sleep(ms) if ms > 0 else _b2op.tick())


def fresh():
    """Before reading the mirror: let pending hub updates in, every few ms."""
    if _b2op.now() - _last_yield >= _YIELD_MS:
        _wait(_b2op.tick())


def now():
    """Milliseconds since the program started."""
    return _b2op.now()


def wall_now():
    return _b2op.wallNow()


def fw_version():
    return str(_b2op.fwVersion)


def port_list():
    return [(str(n), int(i)) for n, i in _b2op.portList().to_py()]


# ── The mirror of the hub's state ──────────────────────────────────────────

def _list(v):
    return v.to_py() if v is not None else None


def buttons():
    return int(_b2op.mirror.buttons)


def battery():
    return _list(_b2op.mirror.battery)


def orientation():
    return _list(_b2op.mirror.orientation)


def motion():
    return _list(_b2op.mirror.motion)


def port(i):
    ports = _b2op.mirror.ports
    if i >= len(ports):
        return None
    p = ports[i]
    return bool(p.known), int(p.type)


def port_values(i, mode):
    return _list(_b2op.portValues(i, mode))


def remote_controls():
    r = _b2op.mirror.remote
    return [c.to_py() for c in r] if r is not None else []


# ── Callbacks ──────────────────────────────────────────────────────────────

def start(fn):
    """Run fn() beside the program; returns something with done()."""

    async def run():
        fn()

    return asyncio.get_event_loop().create_task(run())


def stopping():
    """The program is asked to end: nothing to wake here."""
