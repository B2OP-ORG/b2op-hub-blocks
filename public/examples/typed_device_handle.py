import hub, time
from lpf2 import devices

# port.device(cls) returns a handle for one kind of device that never goes
# away: it works while that kind of device is plugged in and quietly does
# nothing otherwise (commands ignored, readings 0). Start this with nothing
# on port A, plug in a sensor, then swap it for a motor: the motor starts
# turning without the program asking for the device again.

print("Typed Device Handle Example")
print("Plug a motor into port A at any time (try a sensor first)")
print("Hold the center button to stop")

motor = hub.ports.A.device(devices.encoder_motor)
sensor = hub.ports.A.device(devices.color_sensor)

while not hub.buttons.center():
    motor.startPower(50)                 # ignored unless a motor is on port A
    print("color:", sensor.getColorIdx())  # 0 unless a color sensor is on port A
    time.sleep_ms(200)

motor.startPower(0)
