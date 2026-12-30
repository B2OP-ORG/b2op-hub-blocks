# Live-mode runtime: the bridge between the shim modules (hub, lpf2, time,
# ...) and the app. The program runs on the computer; every hub call goes to
# the app through the host module `_live_host`, which talks to the hub:
# _host_pyodide.py in the web app (Pyodide in a Web Worker), _host_pipe.py in
# the desktop app (CPython, messages over pipes). This module and the shims
# are the same in both.

import ast
import contextvars
import sys
import threading
import traceback

import _live_host as _host

class HubError(Exception):
    """A hub-side call failed (the hub's error text)."""


# Set when the program must end (hub.exit() in a callback, the app's stop).
_stopping = False
# Callback generation: stop_callbacks() bumps it; older callbacks stop.
_cb_gen = 0
_task_gen = contextvars.ContextVar("_task_gen", default=None)
_tasks = set()
_tasks_lock = threading.Lock()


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


def call(op, arg):
    """A hub call through the host; blocks until the app answers."""
    _check()
    try:
        r = _host.call(op, arg)
    except _host.Stopped:
        _check()
        raise SystemExit from None
    except Exception as e:
        _check()
        raise HubError(_err_text(e)) from None
    _check()
    return r


def fresh():
    """Before reading the mirror: let pending hub updates in."""
    _check()
    _host.fresh()
    _check()


def sleep_ms(ms):
    """Wait, letting hub updates and callbacks in; 0 just lets them in."""
    _check()
    _host.sleep(max(0, int(ms)))
    _check()


def now():
    """Milliseconds since the program started."""
    return _host.now()


def wall_now():
    return _host.wall_now()


def fw_version():
    return _host.fw_version()


def port_list():
    """The board's ports: [(name, index)]."""
    return _host.port_list()


# ── Hub calls ───────────────────────────────────────────────────────────────

def cmd(*payload):
    """Binary CMD [CmdId, args…] → reply bytes."""
    return call("cmd", bytes(payload))


def hub_exec(code):
    """Python statements on the hub, in the session's context."""
    call("exec", code)


def hub_eval_raw(expr):
    return str(call("eval", expr))


def remote_event(ev):
    """A remote controller event for the app (create / send / set / clear)."""
    call("remote", ev)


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

def buttons():
    """Held buttons: bit 0 center, 1 up, 2 down, 3 left, 4 right."""
    fresh()
    return _host.buttons()


def battery():
    """[mv, pct, state] or None."""
    fresh()
    return _host.battery()


def orientation():
    """[pitch, yaw, roll] or None."""
    fresh()
    return _host.orientation()


def motion():
    """[ax, ay, az, gx, gy, gz, calibrated] or None."""
    fresh()
    return _host.motion()


def port(i):
    """(known, device type) of port i, or None."""
    fresh()
    return _host.port(i)


def port_values(i, mode):
    """The values of port i in an active mode, or None."""
    fresh()
    return _host.port_values(i, mode)


def remote_controls():
    """The remote controller's controls: [{id, name, type, value, at}]."""
    fresh()
    return _host.remote_controls()


# ── Callbacks (hub.buttons.on, ...): like threads on the hub ───────────────

def spawn(fn, *args):
    gen = _cb_gen

    def run():
        _task_gen.set(gen)
        try:
            fn(*args)
        except (_CallbackStopped, SystemExit):
            pass
        except BaseException:
            print_exception(*sys.exc_info())

    t = _host.start(run)
    with _tasks_lock:
        _tasks.add(t)
        for done in [x for x in _tasks if x.done()]:
            _tasks.discard(done)
    return t


def stop_callbacks():
    """Stop every running callback at its next hub call; returns how many."""
    global _cb_gen
    with _tasks_lock:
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
    _host.stopping()


# ── Running the program ─────────────────────────────────────────────────────

def _shown(filename):
    root = _host.PROJECT_ROOT
    return filename[len(root):].replace("\\", "/") if filename.startswith(root) else filename


def print_exception(etype, value, tb):
    """Print a traceback like the hub does, with only the program's own frames."""
    out = sys.stderr
    if isinstance(value, SyntaxError) and value.filename:
        value.filename = _shown(value.filename)
        out.write("".join(traceback.format_exception_only(etype, value)))
        return
    frames = [f for f in traceback.extract_tb(tb) if f.filename.startswith(_host.PROJECT_ROOT)]
    out.write("Traceback (most recent call last):\n")
    for f in frames:
        out.write('  File "%s", line %d, in %s\n' % (_shown(f.filename), f.lineno, f.name))
    out.write("".join(traceback.format_exception_only(etype, value)))


def run_main(path):
    """Run the program file `path`. Returns "" when it ended normally, else the error line."""
    g = {"__name__": "__main__", "__file__": path}
    try:
        with open(path, encoding="utf-8") as f:
            src = f.read()
        exec(compile(src, path, "exec"), g)
        return ""
    except SystemExit:
        return ""
    except BaseException as e:
        print_exception(type(e), e, e.__traceback__)
        return "".join(traceback.format_exception_only(type(e), e)).strip().splitlines()[-1]
