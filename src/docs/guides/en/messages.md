# Messages between hubs

Hubs can send each other short messages over the radio: one robot says `"go"`, the others start driving. It works with or without the editor connected.

In blocks, use the **Messages** category. In Python, use `hub.net`.

## Send a message

```python
import hub

hub.net.send("go")                 # every other hub of this project
hub.net.send("speed", 50)          # with a value
hub.net.send("stop", to="Bolt")    # only the hub called "Bolt"
```

A message has a **name** (like `"go"`, at most 32 letters) and, if you want, a **value**: a number, a text (up to 128 letters), or `True` / `False`.

::: api hub.net.send

## Do something when a message arrives

```python
import hub, time

@hub.net.on("go")
def go(value, sender):
    print(sender, "says go with", value)

while True:          # keep the program running
    time.sleep_ms(50)
```

The function gets the message's value and the name of the hub that sent it. Like a button function, it runs in its own thread while the rest of your program keeps going. In blocks, put **message value** and **sender hub** inside the **when I receive message** block.

![In blocks: sending "go" with the value 50, and what happens when "go" arrives](picture:blocks/message)

::: api hub.net.on

## Check or wait for a message

```python
import hub, time

hub.net.wait("ready")              # wait until "ready" comes
print("ready!")

while True:
    if hub.net.received("go"):     # True once per new "go"
        print("go", hub.net.last("go"))
    time.sleep_ms(20)
```

::: api hub.net.received

::: api hub.net.last

::: api hub.net.wait

## Which hubs hear a message?

- Only hubs running a file of the **same project**. Give each hub its file under **Devices**, then press **Run** (or start the project from the hub's menu, or let a hub without a screen start it by itself).
- A hub never receives its own messages.
- `to=` uses the hub's name. Rename hubs under **Devices**; `hub.net.name()` tells a hub its own name.
- A hub only listens while its program is running and has used `hub.net` once. Messages sent before that are lost, so let a hub say `"ready"` before others start talking to it.
- Radio messages can sometimes get lost. Send important ones again, or wait for an answer.

When the editor is connected, the console shows every message a hub sends (`→`) and receives (`←`).

::: api hub.net.name
