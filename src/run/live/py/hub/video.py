# hub.video in live mode: plays on the hub; blocking calls wait here.
import time

import _live


def is_finished():
    return bool(_live.hub_eval("hub.video.is_finished()"))


def stop():
    _live.hub_exec("hub.video.stop()")


def _start(fn, path, block):
    _live.hub_exec("hub.video.%s(%s, block=False)" % (fn, _live.lit(path)))
    if block:
        while not is_finished():
            time.sleep_ms(20)


def play(path, *, block=True):
    _start("play", path, block)


def play_av(path, *, block=True):
    _start("play_av", path, block)
