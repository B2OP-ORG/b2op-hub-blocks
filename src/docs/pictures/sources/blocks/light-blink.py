import hub, time

for i in range(10):
    hub.led.setColor(255, 0, 0)
    time.sleep(0.2)
    hub.led.setColor(0, 0, 0)
    time.sleep(0.2)
