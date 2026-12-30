import hub
import time

hub.led.setColor(0, 255, 0)   # green light
time.sleep(1)                 # wait one second
hub.led.setColor(255, 0, 0)   # red light
print("Done!")
