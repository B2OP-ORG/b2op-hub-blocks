# LEGO hubs and remotes, the easy way

`lpf2.simple_hub` connects your hub to a LEGO hub or a Powered Up remote over Bluetooth. It finds the motors, lights and sensors by itself, and connects again after the connection was lost.

## Drive a motor

Plug a motor into any port of the LEGO hub, run this and switch the LEGO hub on:

```python
import lpf2, time

train = lpf2.simple_hub()

if train.connect():
    train.setLedColor(lpf2.color.GREEN)
    train.setMotor(50)
    time.sleep(3)
    train.setMotor(0)
else:
    print("No hub found")
```

::: api lpf2.simple_hub.connect

::: api lpf2.simple_hub.setMotor

With several motors, say which one: `train.setMotor(lpf2.port_num.poweredup.B, 50)`. Port numbers depend on the kind of hub — see [Port numbers](doc:api:lpf2.port_num).

## Everything runs in the background

Searching, connecting and sending all happen in the background, like with your own ports: you don't need to call `update()`. Your program just has to keep running, for example in a loop with `time.sleep_ms()`.

## Use a remote

The LEGO remote has two sides with three [buttons](doc:api:lpf2#_button) each: `up` (+), `stop` (red) and `down` (-). Use one `simple_hub` object for the train and one for the remote:

```python
import lpf2, time

train = lpf2.simple_hub()
remote = lpf2.simple_hub(lpf2.hub_type.POWERED_UP_REMOTE)

left = remote.remoteButtons(lpf2.port_num.poweredupremote.LEFT)
left.up.onPressed(lambda: train.setMotor(50))
left.down.onPressed(lambda: train.setMotor(-50))
left.stop.onPressed(lambda: train.setMotor(0))

try:
    while True:
        time.sleep_ms(100)     # your functions are called meanwhile
finally:
    train.setMotor(0)     # also runs when you stop the program
```

You can switch the train and the remote on in any order.

The remote can drive motors on your own hub too: call `hub.ports.A.startPower(80)` in the function instead.

## React to sensors

```python
import lpf2, time

lego = lpf2.simple_hub()
lego.onDistanceChanged(lambda distance: print("Distance:", distance))
lego.onTiltChanged(lambda x, y: print("Tilt:", x, y))
lego.onButtonPressed(lambda: print("Button pressed"))

while True:
    time.sleep_ms(50)
```

::: api lpf2.simple_hub.onDistanceChanged

::: api lpf2.simple_hub.onTiltChanged

Your functions are called while the program sleeps or between two of its steps. Keep them short: the program and your other functions wait for them.

## If the connection drops

The hub searches for it in the background and connects again. Your program goes on meanwhile.

> **Careful:** the last motor power is remembered, so **the motor starts again** after a reconnect. If you don't want that, set it to 0 while the hub is away:

```python
if not train.isConnected():
    train.setMotor(0)
```

## When you need more

`train.hub()` gives you the full [LEGO hub object](doc:guide:remote-control), for example to read the hub's name or turn a motor to a position.

WeDo 2.0 hubs don't work. WeDo 2.0 motors and sensors do, when they are plugged into a Powered Up hub.

Full programs under **Examples**: *Simple button motor*, *Simple local motor*, *Simple sensors* and *Simple train remote*.
