import hub, lpf2
import remote
import time
from lpf2 import devices

basic_motor_a = hub.ports.A.device(devices.basic_motor)

while True:
    basic_motor_a.startPower(remote.speed)
    time.sleep_ms(10)
