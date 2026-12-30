# hub.peripherals in live mode: the numbers of the chips, read from the hub once.
import _live

_cache = None


def __getattr__(name):
    global _cache
    if _cache is None:
        _cache = _live.hub_eval(
            "(lambda b: {k: getattr(b, k) for k in dir(b) if not k.startswith('_')})(hub.peripherals)")
    if name in _cache:
        return _cache[name]
    raise AttributeError("module 'hub.peripherals' has no attribute %r" % name)
