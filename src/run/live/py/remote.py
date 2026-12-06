# `remote` in live mode: the controls are the editor's remote controller
# (no round trip to the hub), and program messages go straight to it.

import _b2op
import _live

INT = 0
FLOAT = 1
BOOL = 2
STR = 3

_TYPES = {int: INT, float: FLOAT, bool: BOOL, str: STR}
_messages = {}  # id -> [name, type, value]


def _controls():
    m = _live.mirror()
    return [c.to_py() for c in m.remote] if m.remote is not None else []


def _default(t):
    return (0, 0.0, False, "")[t]


def _convert(t, value):
    if t == INT:
        if isinstance(value, float) or not isinstance(value, (int, bool)):
            raise TypeError("an INT message needs an int")
        return int(value)
    if t == FLOAT:
        if not isinstance(value, (int, float)) or isinstance(value, bool):
            raise TypeError("a FLOAT message needs a number")
        return float(value)
    if t == BOOL:
        return bool(value)
    if not isinstance(value, str):
        raise TypeError("a STR message needs a str")
    if len(value.encode()) > 255:
        raise ValueError("text longer than 255 bytes")
    return value


def get(name, default=0):
    for c in _controls():
        if c["name"] == name:
            return c["value"]
    for n, _t, v in _messages.values():
        if n == name:
            return v
    return default


def age_ms(name):
    for c in _controls():
        if c["name"] == name:
            return max(0, int(_b2op.wallNow() - c["at"]))
    return None


def items():
    d = {n: v for n, _t, v in _messages.values()}
    for c in _controls():
        d[c["name"]] = c["value"]
    return d


def _host(ev):
    # The editor applies it before answering (its controls update here first).
    _live.wait(_b2op.remote(_live.js_obj(ev)))


def create_message(id, name, type):
    t = _TYPES.get(type, type)
    if not isinstance(id, int) or not 0 <= id <= 255:
        raise ValueError("message id must be 0..255")
    if not isinstance(name, str) or not 1 <= len(name.encode()) <= 32:
        raise ValueError("message name must be 1..32 bytes")
    if t not in (INT, FLOAT, BOOL, STR):
        raise ValueError("bad message type")
    for c in _controls():
        if c["id"] == id:
            if c["name"] == name and c["type"] == t:
                return
            raise ValueError("id %d is the app's control %r" % (id, c["name"]))
        if c["name"] == name:
            raise ValueError("the app already has a control called %r" % name)
    for mid in [k for k, m in _messages.items() if m[0] == name and k != id]:
        del _messages[mid]
    _messages[id] = [name, t, _default(t)]
    _host({"op": "define", "defs": [{"id": id, "name": name, "type": t}]})


def send(id, value):
    for c in _controls():
        if c["id"] == id:
            v = _convert(c["type"], value)
            _host({"op": "set", "values": [{"id": id, "value": v}]})
            return
    m = _messages.get(id)
    if m is None:
        raise ValueError("no control or message with id %r" % (id,))
    m[2] = _convert(m[1], value)
    _host({"op": "set", "values": [{"id": id, "value": m[2]}]})


def __getattr__(name):
    if name.startswith("_"):
        raise AttributeError(name)
    return get(name)
