# `machine` in live mode: the objects (Pin, PWM, ADC, I2C, SPI, UART, ...)
# live on the hub and their methods run there. Pins made with a GPIO number
# read / write their level with fast binary commands.
#
# Interrupt and timer callbacks (Pin.irq, Timer) can't call back into the
# editor: they raise an error in live mode.

import _live
from _live import HubRef

_GPIO_WRITE = 0x24
_GPIO_READ = 0x25


class PinRef(HubRef):
    """A machine.Pin on the hub; value() / on() / off() skip the hub's Python."""

    def __init__(self, expr, gpio=None):
        super().__init__(expr)
        object.__setattr__(self, "_gpio", gpio)

    def value(self, v=None):
        if self._gpio is None:
            return HubRef("%s.value" % self._hub_expr)(*(() if v is None else (v,)))
        if v is None:
            return _live.cmd(_GPIO_READ, self._gpio)[0]
        _live.cmd(_GPIO_WRITE, self._gpio, 1 if v else 0)
        return None

    def __call__(self, v=None):
        return self.value(v)

    def on(self):
        self.value(1)

    def off(self):
        self.value(0)

    def irq(self, *args, **kwargs):
        raise NotImplementedError("Pin.irq is not available in live mode")


class _PinClass(HubRef):
    """machine.Pin: Pin(5, Pin.OUT) makes the pin on the hub and keeps its number."""

    def __call__(self, id, *args, **kwargs):
        name = _live.hub_object("machine.Pin(%s)" % _live.argstr((id,) + args, kwargs))
        return PinRef(name, id if isinstance(id, int) else None)


Pin = _PinClass("machine.Pin")
_live.object_types["Pin"] = PinRef


class _TimerClass(HubRef):
    def __call__(self, *args, **kwargs):
        raise NotImplementedError("machine.Timer is not available in live mode: use time.sleep_ms in a loop")


Timer = _TimerClass("machine.Timer")


def __getattr__(name):
    if name.startswith("__"):
        raise AttributeError(name)
    return HubRef("machine." + name)
