import hub, time

# Which modes is the device on port A sending values for?
# getActiveModes() is a bitmask: bit N set = mode N is active. Only the
# active modes' getValue() is up to date. Plug a motor or sensor into port A,
# press left to switch it to mode 0, right for mode 1; center ends.

port = hub.ports.A


def active_list(mask):
    return [m for m in range(16) if mask & (1 << m)]


last = None
while not hub.buttons.center():
    if hub.buttons.left():
        port.setMode(0)
    elif hub.buttons.right():
        port.setMode(1)

    mask = port.getActiveModes() if port.isDeviceConnected() else 0
    if mask != last:
        last = mask
        modes = active_list(mask)
        print("active modes:", modes or "none")
        for m in modes:
            print("  mode", m, "=", port.getValueStr(m))
    time.sleep_ms(100)
