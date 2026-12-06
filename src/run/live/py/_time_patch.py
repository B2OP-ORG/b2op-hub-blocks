# MicroPython's time functions on top of CPython's `time` module (patched in
# place, so `import time` and `from time import sleep_ms` both see them).
# sleep() really waits without blocking the editor, and lets hub updates and
# button callbacks in.

import time as _t

import _b2op
import _live

_PERIOD = 1 << 30  # MicroPython ticks wrap at 2**30
_HALF = _PERIOD // 2


def sleep_ms(ms):
    ms = max(0, int(ms))
    _live.wait(_b2op.sleep(ms) if ms else _b2op.tick())


def sleep(s):
    sleep_ms(s * 1000)


def sleep_us(us):
    sleep_ms(us // 1000)


def ticks_ms():
    return int(_b2op.now()) % _PERIOD


def ticks_us():
    return int(_b2op.now() * 1000) % _PERIOD


def ticks_cpu():
    return ticks_us()


def ticks_add(ticks, delta):
    return (ticks + delta) % _PERIOD


def ticks_diff(a, b):
    return ((a - b + _HALF) % _PERIOD) - _HALF


for _name, _fn in list(globals().items()):
    if _name.startswith(("sleep", "ticks")):
        setattr(_t, _name, _fn)
