# hub.buttons in live mode: held state from the hub's state stream; on()
# callbacks run as tasks in the editor, one per press (like threads on the hub).
import _live

_BITS = {"center": 0, "up": 1, "down": 2, "left": 3, "right": 4}


def _held(name):
    return bool(int(_live.mirror().buttons) & (1 << _BITS[name]))


def center():
    return _held("center")


def up():
    return _held("up")


def down():
    return _held("down")


def left():
    return _held("left")


def right():
    return _held("right")


def on(name, cb=None):
    if name not in _BITS:
        raise ValueError("unknown button: %r" % (name,))
    if cb is None:
        def deco(fn):
            _live.on_press(name, fn)
            return fn
        return deco
    _live.on_press(name, cb)
    return cb


def off(name):
    _live.on_press(name, None)
