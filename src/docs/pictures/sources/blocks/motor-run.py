import hub, time
from lpf2 import devices

basic_motor_a = hub.ports.A.device(devices.basic_motor)

basic_motor_a.startPower(60)
time.sleep(2)
basic_motor_a.startPower(-60)
time.sleep(2)
basic_motor_a.startPower(0)
