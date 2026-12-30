"""The hub's ports — the sockets where you plug in LEGO motors and sensors.

Use ``hub.ports.A`` to ``hub.ports.F``. Each one is a
:class:`lpf2.local.port`, so you can ask it what's plugged in, drive a
motor or read a sensor.
"""

from lpf2 import port as _port
from lpf2.local import port as _local_port

A: _local_port
"""Port A. Missing on boards without LEGO ports (the generic and devkit boards)."""
B: _local_port
"""Port B. Missing on boards without LEGO ports (the generic and devkit boards)."""
C: _local_port
"""Port C. Missing on boards without LEGO ports (the generic and devkit boards)."""
D: _local_port
"""Port D. Missing on boards without LEGO ports (the generic and devkit boards)."""
E: _local_port
"""Port E. Missing on the B2OP Hub v1.0.x and on boards without LEGO ports."""
F: _local_port
"""Port F. Missing on the B2OP Hub v1.0.x and on boards without LEGO ports."""
LED: _port
"""Advanced: the built-in light, as if it were plugged into a port. Usually use ``hub.led`` instead.

Missing on boards without such a light (the generic boards).
"""
accelerometer: _port
"""Advanced: the built-in accelerometer, as if it were plugged into a port. Usually use ``hub.accelerometer`` instead.

Missing on boards without a motion sensor (the generic and devkit boards).
"""
gyro: _port
"""Advanced: the built-in gyroscope, as if it were plugged into a port. Usually use ``hub.gyro`` instead.

Missing on boards without a motion sensor (the generic and devkit boards).
"""
