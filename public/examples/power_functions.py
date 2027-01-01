"""The buttons of this hub control LEGO Power Functions motors by infrared.

Connect an IR LED (with a resistor) between ID1 of port F and GND, and set the
switch of the IR receiver to 1. Up / down: red output faster / slower,
left / right: blue output backwards / forwards, center: brake both and end.
"""

import hub, lpf2, time

hub.ports.F.disable()  # frees its pins
ir = lpf2.power_functions(hub.board.PORT_F_ID1_PIN, 0)

print("Ready")
try:
    while not hub.buttons.center():
        # Each command takes about half a second
        if hub.buttons.up():
            ir.increment(ir.RED)
        elif hub.buttons.down():
            ir.decrement(ir.RED)
        elif hub.buttons.right():
            ir.setSpeed(ir.BLUE, 60)
        elif hub.buttons.left():
            ir.setSpeed(ir.BLUE, -60)
        time.sleep_ms(10)
finally:
    # The receiver keeps the last speed, also after the program has ended
    ir.setSpeed(ir.RED, ir.BRAKE)
    ir.setSpeed(ir.BLUE, ir.BRAKE)
    hub.ports.D.disable(False)
