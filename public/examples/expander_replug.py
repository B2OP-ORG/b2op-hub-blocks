import lpf2, hub, time

# Port and device objects behind a port expander follow the expander:
# unplug the expander and the motor object goes silent; plug it back in and
# the same expander, sub-port and motor objects work again.

print("Expander Re-plug Example")
print("Connect a port expander to port A and a motor to its port A;")
print("unplug and re-plug the expander while running")
print("Hold the center button to stop")

expander = None
while expander is None and not hub.buttons.center():
    dev = hub.ports.A.device()
    if isinstance(dev, lpf2.devices.port_expander):
        expander = dev
        print("Expander found")
    else:
        time.sleep_ms(100)

sub = expander.getPort(lpf2.port_expander.port_num.A) if expander else None

motor = None
while sub is not None and motor is None and not hub.buttons.center():
    dev = sub.device()
    if isinstance(dev, (lpf2.devices.encoder_motor, lpf2.devices.basic_motor)):
        motor = dev
        print("Motor found:", motor.name())
    else:
        time.sleep_ms(100)

was_connected = True
while sub is not None and motor is not None and not hub.buttons.center():
    connected = sub.isDeviceConnected()
    if connected != was_connected:
        print("Motor reachable" if connected else "Expander or motor unplugged")
        was_connected = connected

    motor.startPower(50)  # ignored while unplugged, runs again after re-plug
    time.sleep_ms(100)

if motor is not None:
    motor.startPower(0)
