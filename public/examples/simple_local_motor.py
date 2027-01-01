"""A LEGO Powered Up remote drives the motors on ports A and B of this hub."""

import hub, lpf2, time

remote = lpf2.simple_hub(lpf2.hub_type.POWERED_UP_REMOTE)
remote.setLedColor(lpf2.color.GREEN)


def drive(side, port):
    """While + or - is held the motor turns; it stops when the button is let go."""
    buttons = remote.remoteButtons(side)
    buttons.up.onPressed(lambda: port.startPower(80))
    buttons.up.onReleased(lambda: port.startPower(0))
    buttons.down.onPressed(lambda: port.startPower(-80))
    buttons.down.onReleased(lambda: port.startPower(0))


drive(lpf2.port_num.poweredupremote.LEFT, hub.ports.A)
drive(lpf2.port_num.poweredupremote.RIGHT, hub.ports.B)

print("Switch the remote on")
while True:
    # The functions above are called meanwhile. A lost connection counts as
    # "button let go", so the motors stop
    time.sleep_ms(100)
