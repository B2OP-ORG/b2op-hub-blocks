# hub.video is not available in live mode yet.


def __getattr__(name):
    raise NotImplementedError("hub.video is not available in live mode yet: turn live mode off to run this program on the hub")
