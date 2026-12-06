# `lpf2.devices` in live mode: typed devices are kept on the hub (so they
# behave exactly like there: mode switching, re-plug tracking) and their
# methods run there. Motor commands and readings the state stream already has
# skip the round trip.

import _b2op
import _live


class _device:
    """A device object on the hub, used from the editor."""

    # Methods that are plain port commands (same as the port's; CMD, no EXEC).
    _PORT_CMDS = ()

    def __init__(self, port, hub_expr):
        self._port = port
        self._hub_expr = hub_expr

    def __repr__(self):
        return "<%s>" % type(self).__name__

    def __getattr__(self, name):
        if name.startswith("_"):
            raise AttributeError(name)
        if self._port is not None and name in self._PORT_CMDS:
            return getattr(self._port, name)

        def call(*args):
            return _live.hub_eval("%s.%s(%s)" % (self._hub_expr, name, ", ".join(_live.lit(a) for a in args)))

        call.__name__ = name
        return call

    def _mode_value(self, mode, dataset=0):
        """The value from the state stream when `mode` is active, else None."""
        if self._port is None:
            return None
        _live.fresh()
        vals = _b2op.portValues(self._port._idx, mode)
        return float(vals[dataset]) if vals is not None and dataset < len(vals) else None


_MOTOR = ("startPower", "setAccTime", "setDecTime", "startSpeed", "startSpeedForTime",
          "startSpeedForDegrees", "gotoAbsPosition", "presetEncoder")


class basic_motor(_device):
    _PORT_CMDS = ("startPower",)


class encoder_motor(_device):
    _PORT_CMDS = _MOTOR


class color_sensor(_device):
    pass


class distance_sensor(_device):
    def getDistance(self):
        v = self._mode_value(0)
        return v if v is not None else _live.hub_eval("%s.getDistance()" % self._hub_expr)


class color_distance_sensor(_device):
    pass


class hub_led(_device):
    def setColor(self, r, g, b):
        if self._port is not None:
            self._port.setRgbColor(r, g, b)
        else:
            _live.hub_eval("%s.setColor(%d, %d, %d)" % (self._hub_expr, r, g, b))

    def setColorIdx(self, color):
        if self._port is not None:
            self._port.setRgbColorIdx(color)
        else:
            _live.hub_eval("%s.setColorIdx(%d)" % (self._hub_expr, color))


class accelerometer(_device):
    pass


class gyroscope(_device):
    pass


class port_expander(_device):
    def getPort(self, port_num):
        raise NotImplementedError("port expanders are not available in live mode")


_CLASSES = {c.__name__: c for c in (basic_motor, encoder_motor, color_sensor, distance_sensor,
                                     color_distance_sensor, hub_led, accelerometer, gyroscope, port_expander)}


def _typed(port, cls):
    """port.device() / port.device(cls): the device object, kept on the hub."""
    if cls is None:
        name = _live.hub_object("%s.device()" % port._hub_expr)
        kind = _live.hub_eval("None if %s is None else type(%s).__name__" % (name, name))
        if kind is None:
            return None
        return _CLASSES.get(kind, _device)(port, name)
    if not (isinstance(cls, type) and issubclass(cls, _device)):
        raise TypeError("device() wants a class from lpf2.devices")
    name = _live.hub_object("%s.device(lpf2.devices.%s)" % (port._hub_expr, cls.__name__))
    return cls(port, name)


def registerDefault():
    pass
