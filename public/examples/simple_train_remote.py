"""A LEGO Powered Up remote drives a LEGO train, with this hub in between.

Left + / -: faster / slower (hold to keep changing), left red button: stop.
Right + / -: color of the lights on both. Switch train and remote on in any
order; both reconnect by themselves.
"""

import lpf2, time

train = lpf2.simple_hub()
remote = lpf2.simple_hub(lpf2.hub_type.POWERED_UP_REMOTE)

speed = 0
color = lpf2.color.PINK


def set_speed(new_speed):
    global speed
    speed = max(-100, min(100, new_speed))
    train.setMotor(speed)
    train.setLight(100 if speed else 0)
    print("Speed:", speed)


def set_color(new_color):
    global color
    color = (new_color - 1) % lpf2.color.RED + 1  # 1 (pink) to 9 (red)
    train.setLedColor(color)
    remote.setLedColor(color)


left = remote.remoteButtons(lpf2.port_num.poweredupremote.LEFT)
left.up.onPressed(lambda: set_speed(speed + 10), 200)
left.down.onPressed(lambda: set_speed(speed - 10), 200)
left.stop.onPressed(lambda: set_speed(0))

right = remote.remoteButtons(lpf2.port_num.poweredupremote.RIGHT)
right.up.onPressed(lambda: set_color(color + 1))
right.down.onPressed(lambda: set_color(color - 1))

set_speed(0)
set_color(color)

try:
    while True:
        if speed and not (train.isConnected() and remote.isConnected()):
            set_speed(0)  # no runaway train
        time.sleep_ms(20)
finally:
    train.setMotor(0)
