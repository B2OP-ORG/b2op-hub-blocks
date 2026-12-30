"""Messages between hubs: one hub sends ``"go"``, the others react.

Hubs talk to each other directly over the radio (ESP-NOW), with or
without the editor connected. A message has a name (1–32 bytes, e.g.
``"go"``) and an optional value (``None``, ``bool``, ``int`` (32-bit),
``float`` or ``str`` of up to 128 bytes).

* Only hubs running a file of the **same project** get a message (the
  project uploaded by the editor; programs outside a project only reach
  other programs outside a project).
* A hub never gets its own messages.
* The radio starts on the first ``hub.net`` call of a program and stops
  when it ends: messages sent while a hub's program hasn't used
  ``hub.net`` yet are lost. Call :func:`name` (or :func:`on`) at the start
  of the program to be ready early.
* Every message is sent three times; the copies are dropped on arrival,
  so each one is still delivered once. Radio messages can still get lost
  now and then: send important ones again, or wait for an answer.

Example::

    import hub, time

    @hub.net.on("go")
    def go(speed, sender):
        print(sender, "says go at", speed)

    hub.net.send("go", 50)                 # every other hub of the project
    hub.net.send("stop", to="Bolt")        # only the hub named "Bolt"
    if hub.net.wait("ready", 5000):        # wait up to 5 s
        print("ready:", hub.net.last("ready"))

Missing on boards without Wi-Fi (ESP32-H2, ESP32-P4).
"""

from typing import Callable, Optional, Union, overload

_Value = Union[None, bool, int, float, str]
_MessageCb = Callable[[_Value, str], None]

def send(name: str, value: _Value = None, *, to: Optional[str] = None) -> None:
    """Send message ``name`` (with an optional ``value``) to the other hubs.

    ``to`` is the name of one hub (as shown in the editor); ``None`` sends
    to every other hub of the project. Takes a few milliseconds.

    Raises ``ValueError`` for a name longer than 32 bytes or a text value
    longer than 128 bytes, ``OverflowError`` for an ``int`` outside the
    32-bit range and ``OSError`` when the radio can't start.
    """
    ...

@overload
def on(name: str) -> Callable[[_MessageCb], _MessageCb]: ...
@overload
def on(name: str, cb: Optional[_MessageCb]) -> Optional[_MessageCb]: ...
def on(name, cb=None):
    """Run a function every time message ``name`` arrives.

    The function gets the message's value and the sender's hub name. It
    runs in its own new thread, like :func:`hub.buttons.on` callbacks, while
    the rest of your program keeps going. :func:`hub.stop_callbacks` stops
    the ones still running; they also stop when your program ends.

    Put it above a function::

        @hub.net.on("go")
        def go(value, sender):
            print("go", value, "from", sender)

    or pass the function directly: ``hub.net.on("go", go)``. Passing
    ``None`` removes it again.
    """
    ...

def off(name: str) -> None:
    """Stop running a function for message ``name`` (see :func:`on`)."""
    ...

def last(name: str) -> _Value:
    """The value of the last ``name`` message this hub got, or ``None``
    when none came yet (also ``None`` for a message sent without a value).
    """
    ...

def received(name: str) -> bool:
    """``True`` if a ``name`` message came since the last time you asked
    (or since :func:`wait` returned). Asking clears it.

    Use it in a loop::

        while True:
            if hub.net.received("go"):
                print("go", hub.net.last("go"))
            time.sleep_ms(10)
    """
    ...

def wait(name: str, timeout_ms: Optional[int] = None) -> bool:
    """Wait until a ``name`` message comes. ``True`` when it came,
    ``False`` when ``timeout_ms`` milliseconds passed first (``None``:
    wait forever). A message that came before the call (and wasn't asked
    for with :func:`received`) counts right away. Read its value with
    :func:`last`.
    """
    ...

def name() -> str:
    """This hub's name: the one other hubs see as the sender and use in
    ``send(..., to=...)``. Rename the hub in the editor's Devices tab.
    """
    ...
