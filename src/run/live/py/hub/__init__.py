# `hub` in live mode: the program runs in the editor and drives the hub.
# Same names as on the hub (see the hub stubs); readings come from the hub's
# state stream, commands go to the hub.

import _b2op
import _live
from lpf2 import devices as _devices
from . import ports, buttons, battery, imu, board  # noqa: F401
from . import log, lcd, video, audio, settings, net  # noqa: F401

fw_version = str(_b2op.fwVersion)

led = _devices.hub_led(ports.LED, "hub.led")
accelerometer = _devices.accelerometer(ports.accelerometer, "hub.accelerometer")
gyro = _devices.gyroscope(ports.gyro, "hub.gyro")


def exit():
    """Stop the program right here."""
    _live.request_exit()
    raise SystemExit


def stop_callbacks():
    """Stop every button / message callback that is still running."""
    return _live.stop_callbacks()


def powerOff():
    _live.hub_exec("hub.powerOff()")
    raise SystemExit


def sd_card():
    raise NotImplementedError("hub.sd_card() is not available in live mode")


def sd_remount():
    _live.hub_exec("hub.sd_remount()")


def usb_msc_mode():
    return bool(_live.hub_eval("hub.usb_msc_mode()"))


def set_usb_msc(enabled):
    _live.hub_exec("hub.set_usb_msc(%s)" % bool(enabled))


def __getattr__(name):
    if name == "i2c":
        raise NotImplementedError("hub.i2c is not available in live mode yet")
    raise AttributeError("module 'hub' has no attribute %r" % name)
