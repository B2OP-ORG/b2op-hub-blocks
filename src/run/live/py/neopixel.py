# `neopixel` in live mode: the pixel buffer is kept here; write() sends it to
# the hub, which clocks it out on the pin (800 kHz WS2812 timing).

import _live
from machine import PinRef

_NEOPIXEL_WRITE = 0x26


class NeoPixel:
    ORDER = (1, 0, 2, 3)

    def __init__(self, pin, n, bpp=3, timing=1):
        gpio = pin if isinstance(pin, int) else getattr(pin, "_gpio", None) if isinstance(pin, PinRef) else None
        if gpio is None:
            raise TypeError("NeoPixel in live mode needs machine.Pin(<GPIO number>)")
        if timing != 1:
            raise NotImplementedError("only 800 kHz NeoPixels (timing=1) work in live mode")
        _live.hub_exec("machine.Pin(%d, machine.Pin.OUT)" % gpio)
        self.pin = pin
        self._gpio = gpio
        self.n = n
        self.bpp = bpp
        self.buf = bytearray(n * bpp)
        self.timing = timing

    def __len__(self):
        return self.n

    def __setitem__(self, i, v):
        if i < 0:
            i += self.n
        offset = i * self.bpp
        for c in range(self.bpp):
            self.buf[offset + self.ORDER[c]] = v[c]

    def __getitem__(self, i):
        if i < 0:
            i += self.n
        offset = i * self.bpp
        return tuple(self.buf[offset + self.ORDER[c]] for c in range(self.bpp))

    def fill(self, v):
        for i in range(self.n):
            self[i] = v

    def write(self):
        _live.cmd(_NEOPIXEL_WRITE, self._gpio, *self.buf)
