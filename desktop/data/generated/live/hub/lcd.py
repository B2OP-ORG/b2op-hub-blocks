# hub.lcd in live mode: every call runs on the hub.
# (The `lvgl` module itself is not available in live mode.)
from _live import HubRef


def __getattr__(name):
    if name.startswith("__"):
        raise AttributeError(name)
    return HubRef("hub.lcd." + name)
