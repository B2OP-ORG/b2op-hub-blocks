# `lpf2.local` in live mode: the hub's own ports (hub.ports.A …).
from . import port  # noqa: F401


def __getattr__(name):
    if name == "emulated_port":
        raise NotImplementedError("lpf2.local.emulated_port is not available in live mode")
    raise AttributeError("module 'lpf2.local' has no attribute %r" % name)
