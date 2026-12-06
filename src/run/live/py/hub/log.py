# hub.log in live mode (the hub's log level).
import _live


def setLevel(level):
    _live.hub_exec("hub.log.setLevel(%d)" % int(level))


def getLevel():
    return int(_live.hub_eval("hub.log.getLevel()"))
