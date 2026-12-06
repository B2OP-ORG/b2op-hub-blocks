# hub.net in live mode: the hub's radio sends and receives; every message
# the hub receives is reported to the editor, which keeps last() / received()
# here and starts on() callbacks (as tasks, like threads on the hub).
import time

import _live

_handlers = {}
_last = {}
_flag = {}
_started = False
_name = None


def _start():
    # The hub's radio starts on its first hub.net call of the program.
    global _started, _name
    if not _started:
        _started = True
        _name = _live.hub_eval("hub.net.name()")


def _on_message(name, value, sender):
    _last[name] = value
    _flag[name] = True
    cb = _handlers.get(name)
    if cb is not None:
        _live.spawn(cb, value, sender)


_live.net_handler = _on_message


def send(name, value=None, *, to=None):
    _start()
    _live.hub_exec("hub.net.send(%s, %s, to=%s)" % (_live.lit(name), _live.lit(value), _live.lit(to)))


def on(name, cb=None):
    _start()
    if cb is None:
        def deco(fn):
            _handlers[name] = fn
            return fn
        return deco
    _handlers[name] = cb
    return cb


def off(name):
    _handlers.pop(name, None)


def last(name):
    _start()
    _live.fresh()
    return _last.get(name)


def received(name):
    _start()
    _live.fresh()
    return bool(_flag.pop(name, False))


def wait(name, timeout_ms=None):
    _start()
    t0 = time.ticks_ms()
    while True:
        if _flag.pop(name, False):
            return True
        if timeout_ms is not None and time.ticks_diff(time.ticks_ms(), t0) >= timeout_ms:
            return False
        time.sleep_ms(5)


def name():
    _start()
    return _name
