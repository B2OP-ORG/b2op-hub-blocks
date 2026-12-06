# Live-mode runtime: the bridge between the shim modules (hub, lpf2, time,
# ...) and the editor. The program runs here, in Pyodide; every hub call goes
# to the editor through the JS module `_b2op`, which talks to the hub.
#
# Blocking calls use JSPI (pyodide.ffi.run_sync): the Python stack is
# suspended until the editor answers. While it is suspended the JS event loop
# runs: the hub's state stream updates the mirror and button callbacks start
# (as asyncio tasks, which run_sync lets block too — like threads on the hub).

import ast
import asyncio
import contextvars
import sys
import traceback

import js
from pyodide.ffi import run_sync, to_js

import _b2op

PROJECT_ROOT = "/project/"


class HubError(Exception):
    """A hub-side call failed (the hub's error text)."""


# Set when the program must end (hub.exit() in a callback, editor stop).
_stopping = False
# Callback generation: stop_callbacks() bumps it; older callbacks stop.
_cb_gen = 0
_task_gen = contextvars.ContextVar("_task_gen", default=None)
_tasks = set()
_last_yield = 0.0
# Freshness of mirror reads: yield to the event loop at least this often (ms).
_YIELD_MS = 10


class _CallbackStopped(BaseException):
    pass


def _check():
    if _stopping:
        raise SystemExit
    g = _task_gen.get()
    if g is not None and g < _cb_gen:
        raise _CallbackStopped


def _err_text(e):
    s = str(e)
    for p in ("Error: ", "JsException: "):
        if s.startswith(p):
            s = s[len(p):]
    # A hub traceback: keep its last line (the exception).
    lines = [l for l in s.strip().splitlines() if l.strip()]
    return lines[-1] if lines else s


def wait(promise):
    """Block until a JS promise settles (the program is suspended meanwhile)."""
    global _last_yield
    _check()
    try:
        r = run_sync(promise)
    except Exception as e:
        _last_yield = _b2op.now()
        _check()
        raise HubError(_err_text(e)) from None
    _last_yield = _b2op.now()
    _check()
    return r


def fresh():
    """Before reading the mirror: let pending hub updates in, every few ms."""
    if _b2op.now() - _last_yield >= _YIELD_MS:
        wait(_b2op.tick())
    else:
        _check()


# ── Hub calls ───────────────────────────────────────────────────────────────

def cmd(*payload):
    """Binary CMD [CmdId, args…] → reply bytes."""
    r = wait(_b2op.cmd(to_js(bytes(payload))))
    return bytes(r.to_py()) if r is not None else b""


def js_obj(v):
    """A Python value as a plain JS value (dicts → objects)."""
    return to_js(v, dict_converter=js.Object.fromEntries)


def hub_exec(code):
    """Python statements on the hub, in the session's context."""
    wait(_b2op.exec_(code))


def hub_eval_raw(expr):
    return str(wait(_b2op.eval_(expr)))


def hub_eval(expr):
    """One expression on the hub → its value (literals only)."""
    r = hub_eval_raw(expr)
    try:
        return ast.literal_eval(r)
    except Exception:
        if r in ("nan", "inf", "-inf"):
            return float(r)
        raise HubError("can't use this hub value in live mode: " + r) from None


def lit(v):
    """A Python literal for `v` in hub-side code (numbers, strings, bytes, None, containers)."""
    if v is None or isinstance(v, (bool, int, str, bytes)):
        return repr(v)
    if isinstance(v, float):
        if v != v:
            return "float('nan')"
        if v in (float("inf"), float("-inf")):
            return "float('%s')" % ("inf" if v > 0 else "-inf")
        return repr(v)
    if isinstance(v, bytearray):
        return "bytearray(%r)" % bytes(v)
    if isinstance(v, (list, tuple)):
        items = ", ".join(lit(x) for x in v)
        return "[%s]" % items if isinstance(v, list) else "(%s%s)" % (items, "," if len(v) == 1 else "")
    if isinstance(v, dict):
        return "{%s}" % ", ".join("%s: %s" % (lit(k), lit(x)) for k, x in v.items())
    ref = getattr(v, "_hub_expr", None)
    if ref:
        return ref
    raise TypeError("can't send %s to the hub in live mode" % type(v).__name__)


def argstr(args, kwargs=None):
    """Call arguments as hub-side source."""
    parts = [lit(a) for a in args]
    parts += ["%s=%s" % (k, lit(v)) for k, v in (kwargs or {}).items()]
    return ", ".join(parts)


class HubRef:
    """Something on the hub, named by a hub expression (a module, class,
    function, constant or object). Attribute access names more of it, calling
    it runs on the hub; values that aren't plain literals stay on the hub as
    new references. Passing it to another hub call passes the hub thing."""

    def __init__(self, expr):
        object.__setattr__(self, "_hub_expr", expr)

    def __getattr__(self, name):
        if name.startswith("__"):
            raise AttributeError(name)
        return HubRef("%s.%s" % (self._hub_expr, name))

    def __setattr__(self, name, value):
        hub_exec("%s.%s = %s" % (self._hub_expr, name, lit(value)))

    def __call__(self, *args, **kwargs):
        return call_expr("%s(%s)" % (self._hub_expr, argstr(args, kwargs)))

    def __getitem__(self, i):
        return call_expr("%s[%s]" % (self._hub_expr, lit(i)))

    def __setitem__(self, i, v):
        hub_exec("%s[%s] = %s" % (self._hub_expr, lit(i), lit(v)))

    def __len__(self):
        return int(hub_eval("len(%s)" % self._hub_expr))

    def _value(self):
        return hub_eval(self._hub_expr)

    def __int__(self):
        return int(self._value())

    __index__ = __int__

    def __float__(self):
        return float(self._value())

    def __bool__(self):
        return bool(self._value())

    def __eq__(self, other):
        o = other._value() if isinstance(other, HubRef) else other
        return self._value() == o

    def __hash__(self):
        return hash(self._hub_expr)

    def __str__(self):
        try:
            return str(self._value())
        except HubError:
            return hub_eval("str(%s)" % self._hub_expr)

    def __repr__(self):
        try:
            return repr(self._value())
        except HubError:
            return "<hub %s>" % self._hub_expr


# Classes for kinds of hub objects (by type name) that do some calls locally.
object_types = {}


def call_expr(expr):
    """Run a hub expression; literals come back as values, objects as references."""
    v = hub_eval("_lv(%s)" % expr)
    if isinstance(v, tuple) and len(v) == 3 and v[0] == "__obj__":
        return object_types.get(v[2], HubRef)("_lo[%d]" % v[1])
    return v


_next_obj = 0


def hub_object(expr):
    """Keep the hub object `expr` evaluates to; returns the expression that names it."""
    global _next_obj
    _next_obj += 1
    name = "_lo[%d]" % _next_obj
    hub_exec("%s = %s" % (name, expr))
    return name


# ── Mirror of the hub's state (filled by its LIVE stream) ───────────────────

def mirror():
    fresh()
    return _b2op.mirror


# ── Callbacks (hub.buttons.on, ...): asyncio tasks, like threads on the hub ─

def spawn(fn, *args):
    gen = _cb_gen

    async def run():
        _task_gen.set(gen)
        try:
            fn(*args)
        except (_CallbackStopped, SystemExit):
            pass
        except BaseException:
            print_exception(*sys.exc_info())

    t = asyncio.get_event_loop().create_task(run())
    _tasks.add(t)
    t.add_done_callback(_tasks.discard)
    return t


def stop_callbacks():
    """Stop every running callback at its next hub call; returns how many."""
    global _cb_gen
    n = sum(1 for t in _tasks if not t.done())
    _cb_gen += 1
    return n


_press_handlers = {}


def on_press(name, fn):
    if fn is None:
        _press_handlers.pop(name, None)
    else:
        _press_handlers[name] = fn


def _on_presses(names):
    # Called by the editor when the hub reports button presses.
    for n in list(names):
        fn = _press_handlers.get(str(n))
        if fn is not None:
            spawn(fn)


# hub.net: the editor reports every message the hub received.
net_handler = None


def _on_net(name, value, sender):
    if net_handler is not None:
        net_handler(str(name), value, str(sender))


def request_exit():
    global _stopping
    _stopping = True


# ── Running the program ─────────────────────────────────────────────────────

def _shown(filename):
    return filename[len(PROJECT_ROOT):] if filename.startswith(PROJECT_ROOT) else filename


def print_exception(etype, value, tb):
    """Print a traceback like the hub does, with only the program's own frames."""
    out = sys.stderr
    if isinstance(value, SyntaxError) and value.filename:
        value.filename = _shown(value.filename)
        out.write("".join(traceback.format_exception_only(etype, value)))
        return
    frames = [f for f in traceback.extract_tb(tb) if f.filename.startswith(PROJECT_ROOT)]
    out.write("Traceback (most recent call last):\n")
    for f in frames:
        out.write('  File "%s", line %d, in %s\n' % (_shown(f.filename), f.lineno, f.name))
    out.write("".join(traceback.format_exception_only(etype, value)))


def run_main(path):
    """Run the program file `path`. Returns "" when it ended normally, else the error line."""
    g = {"__name__": "__main__", "__file__": path}
    try:
        with open(path) as f:
            src = f.read()
        exec(compile(src, path, "exec"), g)
        return ""
    except SystemExit:
        return ""
    except BaseException as e:
        print_exception(type(e), e, e.__traceback__)
        return "".join(traceback.format_exception_only(type(e), e)).strip().splitlines()[-1]
