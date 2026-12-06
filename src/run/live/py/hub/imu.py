# hub.imu in live mode: angles and motion from the hub's state stream.
import math

import _live


class _vec3:
    def __init__(self, x, y, z):
        self.x = x
        self.y = y
        self.z = z

    def length(self):
        return math.sqrt(self.x * self.x + self.y * self.y + self.z * self.z)

    def distance_to(self, other):
        return _vec3(self.x - other.x, self.y - other.y, self.z - other.z).length()

    def __repr__(self):
        return "vec3(%g, %g, %g)" % (self.x, self.y, self.z)


_ANGLES = {"pitch": 0, "yaw": 1, "roll": 2}


def _hub_vec(name):
    x, y, z = _live.hub_eval("(lambda v: (v.x, v.y, v.z))(hub.imu.%s)" % name)
    return _vec3(x, y, z)


def __getattr__(name):
    m = _live.mirror()
    if name in _ANGLES:
        o = m.orientation
        if o is not None:
            return float(o[_ANGLES[name]])
        return float(_live.hub_eval("hub.imu." + name))
    if name in ("acceleration", "gyro_rate", "calibrated"):
        mo = m.motion
        if mo is not None:
            v = mo.to_py()
            if name == "acceleration":
                return _vec3(v[0], v[1], v[2])
            if name == "gyro_rate":
                return _vec3(v[3], v[4], v[5])
            return bool(v[6])
        if name == "calibrated":
            return bool(_live.hub_eval("hub.imu.calibrated"))
        return _hub_vec(name)
    if name in ("pitch_accel", "roll_accel", "pitch_gyro", "yaw_gyro", "roll_gyro"):
        return float(_live.hub_eval("hub.imu." + name))
    raise AttributeError("module 'hub.imu' has no attribute %r" % name)


def reset():
    _live.hub_exec("hub.imu.reset()")


def start_calibration():
    return bool(_live.hub_eval("hub.imu.start_calibration()"))


def save_calibration():
    return bool(_live.hub_eval("hub.imu.save_calibration()"))
