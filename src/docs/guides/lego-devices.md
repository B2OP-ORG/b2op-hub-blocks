# LEGO devices

LEGO Powered Up motors, sensors and lights plug into the hub's [ports](doc:guide:ports). The `lpf2` module is how you talk to them.

## Three steps

1. **Find the port**: `port = hub.ports.A`
2. **Check something's there**: `port.isDeviceConnected()`
3. **Get the device**: `dev = port.device()` — and use its functions.

```python
import hub, time

port = hub.ports.A
while not port.isDeviceConnected():
    print("Plug something into port A...")
    time.sleep(1)

dev = port.device()
print("Found:", dev.name())
```

## What kind of device did I get?

`device()` gives you an object that matches what's plugged in:

| Plugged in | You get | Guide |
|---|---|---|
| Technic / BOOST motor | [encoder_motor](doc:api:lpf2.devices#encoder_motor) | [Motors](doc:guide:motors) |
| Train or simple motor | [basic_motor](doc:api:lpf2.devices#basic_motor) | [Motors](doc:guide:motors) |
| Technic Color Sensor | [color_sensor](doc:api:lpf2.devices#color_sensor) | [Sensors](doc:guide:sensors) |
| Technic Distance Sensor | [distance_sensor](doc:api:lpf2.devices#distance_sensor) | [Sensors](doc:guide:sensors) |
| BOOST Color & Distance Sensor | [color_distance_sensor](doc:api:lpf2.devices#color_distance_sensor) | [Sensors](doc:guide:sensors) |
| Port Expander | [port_expander](doc:api:lpf2.devices#port_expander) | [Port expander](doc:guide:port-expander) |

To check in code, use `isinstance`:

```python
from lpf2 import devices

dev = hub.ports.A.device()
if isinstance(dev, devices.encoder_motor):
    dev.startSpeed(50)
```

## Updates happen by themselves

The hub keeps every port up to date many times per second. Your program just reads the latest values whenever it wants.

## Unplugging and plugging back in

A device object follows its port, so you only need to call `device()` once:

- **Unplugged** — the object quietly does nothing. Commands are ignored and readings return `0`. No error. (`port.device()` gives `None` meanwhile.)
- **Plugged back in** with the same kind of device — even a different motor of the same kind — the **same object** works again.
- **A different kind of device** plugged in (say a sensor where the motor was) — the old object stays quiet for good. Call `device()` again to get the new one.

```python
motor = hub.ports.A.device()
while True:
    motor.startPower(50)   # ignored while unplugged, runs after re-plug
    time.sleep_ms(100)
```

Use `port.isDeviceConnected()` if you want to know whether it's plugged in right now. The *Motor replug* example in the Examples tab shows a full program.

## Older motors (EV3)

LEGO MINDSTORMS EV3 motors don't tell the hub what they are. Tell the port yourself:

::: api lpf2.local.port.forceDeviceType
