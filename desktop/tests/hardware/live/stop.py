# Live mode on a real hub: runs until the hub is told to stop (--stop-after=N).
import time

print("running")
while True:
    time.sleep_ms(100)
