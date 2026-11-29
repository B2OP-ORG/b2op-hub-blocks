import lpf2, hub, time

# A device object from port.device() follows its port: while the motor is
# unplugged its methods are silently ignored, and once the same kind of
# motor is plugged back in the same object works again. Only plugging in a
# different kind of device (e.g. a sensor) retires it for good.

print("Motor Re-plug Example")
print("Connect a motor to port A; unplug and re-plug it while running")
print("Hold the center button to stop")

port = hub.ports.A

motor = None
while motor is None and not hub.buttons.center():
    dev = port.device()
    if isinstance(dev, (lpf2.devices.encoder_motor, lpf2.devices.basic_motor)):
        motor = dev
        print("Motor found:", motor.name())
    else:
        time.sleep_ms(100)

was_connected = True
while motor is not None and not hub.buttons.center():
    connected = port.isDeviceConnected()
    if connected != was_connected:
        print("Motor plugged in" if connected else "Motor unplugged")
        was_connected = connected

    motor.startPower(50)  # ignored while unplugged, runs again after re-plug
    time.sleep_ms(100)

if motor is not None:
    motor.startPower(0)
