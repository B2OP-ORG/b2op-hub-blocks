import hub
from lpf2 import devices

motor_a = hub.ports.A.device(devices.encoder_motor)

motor_a.startSpeedForDegrees(360, 40)
motor_a.startSpeedForDegrees(90, -40)
