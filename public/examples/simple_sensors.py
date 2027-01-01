"""Prints what the sensors on a LEGO hub see.

Works with WeDo 2.0 tilt and motion sensors, the BOOST color & distance sensor
and the tilt sensor in the BOOST Move Hub. Sensors can be swapped at any time.
"""

import lpf2, time

lego = lpf2.simple_hub()

# Without a port: the first sensor of its kind that is found
lego.onDistanceChanged(lambda distance: print("Distance:", distance))
lego.onTiltChanged(lambda x, y: print("Tilt: x =", x, "y =", y))

lego.onButtonPressed(lambda: print("Button pressed"))
lego.onButtonReleased(lambda: print("Button released"))

print("Switch the LEGO hub on")
connected = False
while True:
    time.sleep_ms(50)
    if lego.isConnected() != connected:
        connected = not connected
        print("Connected" if connected else "Disconnected")
