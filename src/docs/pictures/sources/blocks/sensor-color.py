import hub, lpf2
import time
from lpf2 import devices

color_sensor_b = hub.ports.B.device(devices.color_sensor)

while True:
    if color_sensor_b.getColorIdx() == lpf2.color.RED:
        print("Red!")
    time.sleep_ms(10)
