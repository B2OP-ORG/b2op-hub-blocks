"""The up / down buttons of this hub drive a motor on a LEGO hub; center stops it.

The motor can be on any port of the LEGO hub. Press the LEGO hub's button to
change the color of its light.
"""

import hub, lpf2, time

lego = lpf2.simple_hub()
color = lpf2.color.PINK


def next_color():
    global color
    color = color % lpf2.color.RED + 1  # 1 (pink) to 9 (red)
    lego.setLedColor(color)


lego.onButtonPressed(next_color)
lego.setLedColor(color)

print("Switch the LEGO hub on")
if not lego.connect():
    print("No hub found")
    hub.exit()
print("Connected to", lego.hub().getName())

try:
    while lego.isConnected():
        if hub.buttons.up():
            lego.setMotor(60)
        elif hub.buttons.down():
            lego.setMotor(-60)
        elif hub.buttons.center():
            lego.setMotor(0)
        time.sleep_ms(10)
finally:
    lego.setMotor(0)
