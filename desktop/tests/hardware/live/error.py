# Live mode on a real hub: an error ends the session with it.
import hub


def f():
    return hub.battery.percent() / 0


f()
