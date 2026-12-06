# hub.lcd is not available in live mode yet.


def __getattr__(name):
    raise NotImplementedError("hub.lcd is not available in live mode yet: turn live mode off to run this program on the hub")
