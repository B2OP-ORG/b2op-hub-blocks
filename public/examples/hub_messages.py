# Messages between hubs (hub.net, ESP-NOW): run this on two or more hubs.
#
# Every 2 s each hub sends "ping" with a counter to all the other hubs.
# A hub that gets a "ping" answers the sender alone with "pong".
# The main loop also polls for "hello" messages, the other way to receive.
#
# Hubs only hear each other when they run a file of the same editor project
# (or, like when you run this file on its own, all run outside a project).
import hub, time

me = hub.net.name()
print("I am", me)


@hub.net.on("ping")
def on_ping(count, sender):
    print("ping", count, "from", sender)
    hub.net.send("pong", count, to=sender)


@hub.net.on("pong")
def on_pong(count, sender):
    print("pong", count, "from", sender)


hub.net.send("hello", me)  # sent once: hubs whose program starts later miss it
count = 0
while True:
    if hub.net.received("hello"):
        print("hello from", hub.net.last("hello"))
    count += 1
    hub.net.send("ping", count)
    time.sleep(2)
