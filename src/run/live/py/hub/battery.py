# hub.battery in live mode (from the hub's state stream).
import _live

UNKNOWN = 0
ON_BATTERY = 1
CHARGING = 2
FULLY_CHARGED = 3


def _batt():
    b = _live.mirror().battery
    return b.to_py() if b is not None else None


def voltage():
    b = _batt()
    return int(b[0]) if b else int(_live.hub_eval("hub.battery.voltage()"))


def percent():
    b = _batt()
    return int(b[1]) if b else int(_live.hub_eval("hub.battery.percent()"))


def state():
    b = _batt()
    return int(b[2]) if b else int(_live.hub_eval("hub.battery.state()"))


def charging():
    return state() == CHARGING


def fully_charged():
    return state() == FULLY_CHARGED
