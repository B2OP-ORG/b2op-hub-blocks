# hub.board in live mode: the board's constants, read from the hub once.
import _live

_cache = None


def __getattr__(name):
    global _cache
    if _cache is None:
        _cache = _live.hub_eval(
            "(lambda b: {k: getattr(b, k) for k in dir(b) if not k.startswith('_')})(hub.board)")
    if name in _cache:
        return _cache[name]
    raise AttributeError("module 'hub.board' has no attribute %r" % name)
