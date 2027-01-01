# `lpf2` in live mode: ports and devices of the hub, driven from the editor.
#
# Motor / light commands are binary CMDs; readings of the device's active
# modes come from the hub's state stream (no round trip); everything else
# runs on the hub (EXEC) and comes back as a value.

import struct

import _live
from . import devices  # noqa: F401  (lpf2.devices, like on the hub)

# CMD ids (protocol CMD table)
_MOTOR_START_POWER = 0x01
_MOTOR_START_SPEED = 0x02
_MOTOR_START_SPEED_TIME = 0x03
_MOTOR_START_SPEED_DEG = 0x04
_MOTOR_GOTO_ABS_POS = 0x05
_MOTOR_PRESET_ENCODER = 0x06
_MOTOR_SET_ACC_TIME = 0x07
_MOTOR_SET_DEC_TIME = 0x08
_PORT_SET_RGB = 0x09
_PORT_SET_RGB_IDX = 0x0A
_PORT_WRITE_DATA = 0x0C
_PORT_GET_VALUE = 0x10
_PORT_FORCE_DEVICE_TYPE = 0x12


def _u16(n):
    n &= 0xFFFF
    return (n >> 8, n & 0xFF)


def _u32(n):
    n &= 0xFFFFFFFF
    return (n >> 24, (n >> 16) & 0xFF, (n >> 8) & 0xFF, n & 0xFF)


def _clamp(v, lo, hi):
    return max(lo, min(hi, int(v)))


class mode:
    """A mode descriptor (what port.getMode() returns), copied from the hub."""

    def __init__(self, fields):
        self.__dict__.update(fields)

    def __repr__(self):
        return "<mode %s>" % getattr(self, "name", "?")


_MODE_FIELDS = ("name", "min", "max", "PCTmin", "PCTmax", "SImin", "SImax", "inMapping", "outMapping",
                "dataSets", "format", "figures", "decimals", "motorBias", "flags", "rawData")


class port:
    """A port of the hub (hub.ports.A …)."""

    def __init__(self, idx, hub_expr):
        self._idx = idx
        self._hub_expr = hub_expr

    def __repr__(self):
        return "<port %s>" % self._hub_expr.rsplit(".", 1)[-1]

    def _cmd(self, cmd_id, *args):
        return _live.cmd(cmd_id, self._idx, *args)

    def _call(self, method, *args):
        return _live.hub_eval("%s.%s(%s)" % (self._hub_expr, method, ", ".join(_live.lit(a) for a in args)))

    def _mirror(self):
        """(known, device type) from the hub's state stream, or None."""
        return _live.port(self._idx)

    # ── Setup ───────────────────────────────────────────────────────────────
    def init(self):
        pass

    def update(self):
        pass

    def disable(self, disable=True):
        self._call("disable", bool(disable))

    def enable(self):
        self._call("enable")

    def isDisabled(self):
        return bool(self._call("isDisabled"))

    # ── Device ──────────────────────────────────────────────────────────────
    def device(self, cls=None):
        return devices._typed(self, cls)

    def getDeviceType(self):
        p = self._mirror()
        if p is not None and p[0]:
            return p[1]
        return int(self._call("getDeviceType"))

    def isDeviceConnected(self):
        p = self._mirror()
        if p is not None and p[0]:
            return p[1] != 0
        return bool(self._call("isDeviceConnected"))

    # ── Output ──────────────────────────────────────────────────────────────
    def writeData(self, mode, buf):
        data = bytes(buf)
        self._cmd(_PORT_WRITE_DATA, mode & 0xFF, *data)
        return 0

    def startPower(self, pw):
        self._cmd(_MOTOR_START_POWER, _clamp(pw, -100, 100) & 0xFF)

    def setAccTime(self, time, profile=1):
        self._cmd(_MOTOR_SET_ACC_TIME, *_u16(time), profile & 0xFF)

    def setDecTime(self, time, profile=1):
        self._cmd(_MOTOR_SET_DEC_TIME, *_u16(time), profile & 0xFF)

    def startSpeed(self, speed=100, maxPower=100, useProfile=0):
        self._cmd(_MOTOR_START_SPEED, _clamp(speed, -100, 100) & 0xFF, _clamp(maxPower, 0, 100))

    def startSpeedForTime(self, time, speed=100, maxPower=100, endState=0, useProfile=0):
        self._cmd(_MOTOR_START_SPEED_TIME, *_u16(time), _clamp(speed, -100, 100) & 0xFF,
                  _clamp(maxPower, 0, 100), endState & 0xFF)

    def startSpeedForDegrees(self, degrees, speed=100, maxPower=100, endState=0, useProfile=0):
        self._cmd(_MOTOR_START_SPEED_DEG, *_u32(degrees), _clamp(speed, -100, 100) & 0xFF,
                  _clamp(maxPower, 0, 100), endState & 0xFF)

    def gotoAbsPosition(self, absPos, speed=100, maxPower=100, endState=0, useProfile=0):
        self._cmd(_MOTOR_GOTO_ABS_POS, *_u32(absPos), _clamp(speed, 0, 100),
                  _clamp(maxPower, 0, 100), endState & 0xFF)

    def presetEncoder(self, pos):
        self._cmd(_MOTOR_PRESET_ENCODER, *_u32(pos))

    def setRgbColorIdx(self, idx):
        self._cmd(_PORT_SET_RGB_IDX, idx & 0xFF)

    def setRgbColor(self, r, g, b):
        self._cmd(_PORT_SET_RGB, r & 0xFF, g & 0xFF, b & 0xFF)

    # ── Modes ───────────────────────────────────────────────────────────────
    def setMode(self, mode, delta=1.0):
        return int(self._call("setMode", int(mode), float(delta)) or 0)

    def setModeCombo(self, idx, deltas=()):
        return int(self._call("setModeCombo", int(idx), tuple(float(d) for d in deltas)) or 0)

    def getActiveModes(self):
        return int(self._call("getActiveModes"))

    def getModeCount(self):
        return int(self._call("getModeCount"))

    def getViewCount(self):
        return int(self._call("getViewCount"))

    def getModeComboCount(self):
        return int(self._call("getModeComboCount"))

    def getModeCombo(self, combo):
        return int(self._call("getModeCombo", int(combo)))

    def getInputModes(self):
        return int(self._call("getInputModes"))

    def getOutputModes(self):
        return int(self._call("getOutputModes"))

    def getCapabilities(self):
        return int(self._call("getCapabilities"))

    def getInfoStr(self):
        return str(self._call("getInfoStr"))

    def getMode(self, num):
        fields = ", ".join("%r: m.%s" % (f, f) for f in _MODE_FIELDS)
        d = _live.hub_eval("(lambda m: None if m is None else {%s})(%s.getMode(%d))" % (fields, self._hub_expr, int(num)))
        return None if d is None else mode(d)

    # ── Values ──────────────────────────────────────────────────────────────
    def getValue(self, mode, dataSet=0):
        p = self._mirror()
        if p is not None:
            vals = _live.port_values(self._idx, int(mode))
            if vals is not None and dataSet < len(vals):
                return float(vals[dataSet])
        r = self._cmd(_PORT_GET_VALUE, mode & 0xFF, dataSet & 0xFF)
        return struct.unpack_from("<f", r)[0] if len(r) >= 4 else 0.0

    def getValueStr(self, mode):
        return str(self._call("getValueStr", int(mode)))

    def speedToRaw(self, speed):
        speed = _clamp(speed, -100, 100)
        if speed == 0:
            return 127
        if speed > 0:
            return speed * 126 // 100
        return 255 - (-speed * 127 // 100)

    def rawToSpeed(self, raw):
        raw &= 0xFF
        if raw == 127:
            return 0
        if raw < 127:
            return raw * 100 // 126
        return -((255 - raw) * 100 // 127)

    # local ports
    def forceDeviceType(self, type):
        self._cmd(_PORT_FORCE_DEVICE_TYPE, *_u16(type))


# ── Enumerations (device_type, color, ...): values come from the hub once ──

_ENUMS = ("device_type", "color", "hub_type", "hub_property", "alerts", "battery_type", "button_state",
          "motor_setting")
_PORT_NUMS = ("controlplus", "duplotrain", "mario", "movehub", "poweredup", "poweredupremote")
_enum_cache = {}


class _Enum:
    def __init__(self, name, values):
        self._name = name
        self.__dict__.update(values)

    def __repr__(self):
        return "<lpf2.%s>" % self._name


def _enum(name):
    if name not in _enum_cache:
        values = _live.hub_eval(
            "(lambda c: {k: getattr(c, k) for k in dir(c) if not k.startswith('_') "
            "and isinstance(getattr(c, k), (int, float, str))})(lpf2.%s)" % name)
        _enum_cache[name] = _Enum(name, values)
    return _enum_cache[name]


class _PortNum:
    """lpf2.port_num: one enumeration for each kind of hub."""

    def __getattr__(self, name):
        if name in _PORT_NUMS:
            return _enum("port_num." + name)
        raise AttributeError("module 'lpf2.port_num' has no attribute %r" % name)


port_num = _PortNum()


def __getattr__(name):
    if name == "__version__":
        v = _live.hub_eval("lpf2.__version__")
        globals()["__version__"] = v
        return v
    if name in _ENUMS:
        return _enum(name)
    if name in ("hub", "simple_hub", "hub_emulation", "power_functions", "battery", "version", "device_descriptor", "remote"):
        raise NotImplementedError("lpf2.%s is not available in live mode" % name)
    raise AttributeError("module 'lpf2' has no attribute %r" % name)
