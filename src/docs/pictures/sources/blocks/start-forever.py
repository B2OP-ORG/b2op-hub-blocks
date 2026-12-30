import hub, lpf2
import time

hub.imu.reset()
while True:
    print(hub.imu.pitch)
    time.sleep_ms(10)
