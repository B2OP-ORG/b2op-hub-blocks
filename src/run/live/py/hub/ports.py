# hub.ports in live mode.
import _b2op
from lpf2 import port as _port

# Ports this board has (from the editor's board profile), plus the built-in ones.
for _name, _idx in _b2op.portList().to_py():
    globals()[_name] = _port(_idx, "hub.ports." + _name)
LED = _port(6, "hub.ports.LED")
accelerometer = _port(7, "hub.ports.accelerometer")
gyro = _port(8, "hub.ports.gyro")
