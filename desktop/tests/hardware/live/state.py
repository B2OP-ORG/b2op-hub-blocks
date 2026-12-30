# Live mode on a real hub: the hub's state from the stream, hub calls, their round trip.
# Reads only: nothing moves, nothing is written. b2op_hardware_check <port> liverun state.py
import _live
import hub
import time

print("firmware", hub.fw_version)
print("battery", hub.battery.voltage(), "mV", hub.battery.percent(), "%")
print("buttons", hub.buttons.center(), hub.buttons.left(), "pitch", round(hub.imu.pitch, 1))
t0 = time.ticks_ms()
for _ in range(50):
    _live.hub_eval("1")
print("EVAL round trip", time.ticks_diff(time.ticks_ms(), t0) / 50, "ms")
t0 = time.ticks_ms()
for _ in range(50):
    _live.cmd(0x20)  # HUB_GET_BATTERY
print("CMD round trip", time.ticks_diff(time.ticks_ms(), t0) / 50, "ms")
t0 = time.ticks_ms()
n = 0
while time.ticks_diff(time.ticks_ms(), t0) < 500:
    hub.battery.percent()
    n += 1
print("mirror reads in 0.5 s:", n)
