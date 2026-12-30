import hub, lpf2
import time
import menu

menu.show()
while True:
    menu.speed_bar.set_value(int(hub.imu.pitch), False)
    time.sleep_ms(10)
