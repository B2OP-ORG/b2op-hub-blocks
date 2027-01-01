# Power Functions motors (infrared)

Power Functions is the LEGO motor system from before Powered Up. Its infrared receiver has a red and a blue output for motors. With an infrared LED, your hub can control it like the LEGO remote does.

## What you need

- A Power Functions IR receiver with its battery box and motors.
- An infrared (IR) LED and a resistor, connected between a free pin and GND.

If your hub has no free pins, use one of a port with nothing plugged into it, as below: the LED goes between ID1 of port F and GND. The pin must belong to the ESP32 itself, not to an I/O chip (currently only ports E and F satisfy this).

## Drive a motor

Set the switch on the receiver to 1 and point the LED at it:

```python
import hub, lpf2, time

hub.ports.F.disable()     # frees the pins of port F
ir = lpf2.power_functions(hub.board.PORT_F_ID1_PIN)

ir.setSpeed(ir.RED, 50)
time.sleep(2)
ir.setSpeed(ir.RED, ir.BRAKE)
```

::: api lpf2.power_functions.setSpeed

> **Careful:** the receiver keeps the last speed, even after your program has ended. Always stop the motors at the end.

If the switch is on another number, give the channel, which is **one less**: `lpf2.power_functions(hub.board.PORT_F_ID1_PIN, 2)` is for switch position 3.

## Step by step

```python
ir.increment(ir.BLUE)     # one step faster
ir.decrement(ir.BLUE)     # one step slower, then backwards
```

## Both motors at once

::: api lpf2.power_functions.setSpeeds

```python
for i in range(10):
    ir.setSpeeds(60, -60)     # keep sending it
```

## Good to know

- Every command takes about half a second, so this isn't for quick reactions.
- The receiver never answers: your program can't tell whether a command arrived. If nothing happens, check the switch and where the LED points.

The *Power functions* example under **Examples** controls two motors with the hub's buttons.
