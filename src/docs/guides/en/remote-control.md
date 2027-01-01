# Controlling other LEGO hubs

Your hub can connect to another LEGO hub over Bluetooth — a Powered Up hub, a Technic Control+ hub, a BOOST Move hub and more — and use its motors and sensors as if they were plugged into your own hub.

> Only want to run motors and react to buttons and sensors? [The easy way](doc:guide:simple-hub) needs less code.

## Connect

```python
import lpf2, time

other = lpf2.hub()
other.init()                     # start searching

while not other.isConnected():   # turn the other hub on now
    time.sleep_ms(10)
while not other.infoReady():
    time.sleep_ms(10)

print("Connected to", other.getName())
```

::: api lpf2.hub.init

::: api lpf2.hub.infoReady

## Use its ports

```python
port = other.getPort(lpf2.port_num.poweredup.A)
if port is not None:
    port.startPower(50)
```

::: api lpf2.hub.getPort

Port numbers depend on the kind of hub — see [Port numbers](doc:api:lpf2.port_num).

The hub does all the Bluetooth work in the background: you don't need to call `update()`.

## If the connection drops

Keep the port (and devices from `port.device()`) as long as you like. While the Bluetooth link is down, the port shows no device and its devices quietly do nothing. When the other hub reconnects with the same devices, the same objects work again — no need to ask for them again.

## More

```python
print(other.getHubType())          # see lpf2.hub_type
other.setName("Train 1")           # rename it
other.shutDownHub()                # turn it off
```

The *Remote* example under **Examples** shows a full program.
