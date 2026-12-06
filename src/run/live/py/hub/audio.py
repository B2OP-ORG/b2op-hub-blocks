# hub.audio in live mode: sound plays on the hub. Blocking calls start it
# there without blocking, then wait here (the hub stays free for other calls).
import time

import _live
from _live import HubRef


def _start(fn, args, kwargs, block):
    kwargs = dict(kwargs)
    kwargs["block"] = False
    _live.call_expr("hub.audio.%s(%s)" % (fn, _live.argstr(args, kwargs)))
    if block:
        while not is_finished():
            time.sleep_ms(20)


def is_finished():
    return bool(_live.hub_eval("hub.audio.is_finished()"))


def stop():
    _live.hub_exec("hub.audio.stop()")


def play(path, *, rate=44100, bits=16, channels=1, block=True):
    _start("play", (path,), {"rate": rate, "bits": bits, "channels": channels}, block)


def beep(freq, duration_ms, *, block=True):
    _start("beep", (freq, duration_ms), {}, block)


def note(note, length, *, block=True):
    _start("note", (note, length), {}, block)


def play_melody(name, *, block=True):
    _start("play_melody", (name,), {}, block)


def play_melody_from_list(melody, block=True):
    _start("play_melody_from_list", (list(melody),), {}, block)


def play_midi(path, *, block=True):
    _start("play_midi", (path,), {}, block)


def __getattr__(name):
    if name.startswith("__"):
        raise AttributeError(name)
    return HubRef("hub.audio." + name)
