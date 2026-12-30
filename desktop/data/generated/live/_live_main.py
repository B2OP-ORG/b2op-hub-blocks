# Live mode in the desktop app: the program's start. The app runs
#
#     python -I -u _live_main.py <message pipe in> <message pipe out>
#
# (descriptors on Linux, handles on Windows), loads the shims, says READY and
# waits for START with the project folder, the entry file and the hub's state.
# Then the program runs; DONE reports how it ended.

import os
import sys


def _pipe(arg, write):
    n = int(arg)
    if os.name == "nt":
        import msvcrt
        return msvcrt.open_osfhandle(n, (os.O_WRONLY if write else os.O_RDONLY) | os.O_BINARY)
    return n


def main():
    shims = os.path.dirname(os.path.abspath(__file__))
    # -I leaves the script's folder out: only the shims and, later, the program's folder.
    sys.path.insert(0, shims)
    import _host_pipe

    sys.modules["_live_host"] = _host_pipe
    _host_pipe.connect(_pipe(sys.argv[1], False), _pipe(sys.argv[2], True))
    import _live
    import _time_patch  # noqa: F401

    _host_pipe.ready()
    start = _host_pipe.wait_start()
    root = start["root"]
    entry = os.path.join(root, *start["entry"].split("/"))
    sys.path.insert(0, os.path.dirname(entry))
    os.chdir(root)
    sys.argv = [entry]
    error = _live.run_main(entry)
    try:
        sys.stdout.flush()
        sys.stderr.flush()
    except Exception:
        pass
    _host_pipe.done(error)
    # Callbacks still running end with the program, as in the web app.
    os._exit(0)


main()
