# hub.settings in live mode: read and changed on the hub
# (`hub.settings.ble_adv = False` sets it there; save() stores them).
import sys
import types

import _live

_NAMES = ("allow_full_fs", "usb_msc", "ble_adv", "show_batt_pct")


class _Settings(types.ModuleType):
    def __getattr__(self, name):
        if name in _NAMES:
            return bool(_live.hub_eval("hub.settings." + name))
        raise AttributeError("module 'hub.settings' has no attribute %r" % name)

    def __setattr__(self, name, value):
        if name in _NAMES:
            _live.hub_exec("hub.settings.%s = %s" % (name, bool(value)))
        else:
            super().__setattr__(name, value)


def save():
    _live.hub_exec("hub.settings.save()")


sys.modules[__name__].__class__ = _Settings
