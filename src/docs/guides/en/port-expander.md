# Port expander

A port expander plugs into one port and gives you four more.

::: setup
expander: lpf2.devices.port_expander
:::
```python
import hub
from lpf2 import port_expander

expander = hub.ports.A.device()
sub = expander.getPort(port_expander.port_num.A)
if sub.isDeviceConnected():
    sub.startPower(50)
```

::: api lpf2.devices.port_expander.getPort

Each expander port works just like `hub.ports.A`. The *Expander* example under **Examples** shows more.

## Unplugging the expander

Keep the expander port and its devices in variables as long as you like — they follow the expander:

- **Expander unplugged** — its ports show no device, and devices on them quietly do nothing.
- **Expander plugged back in** — the same expander, ports and devices work again.
- **Something else plugged in instead of the expander** — its ports stay quiet for good.

The *Expander replug* example shows this with a motor.

## Building your own (advanced)

You can also make a **pretend** expander that combines several ports into one — for example to give another LEGO hub more ports. See [lpf2.port_expander](doc:api:lpf2.port_expander) and [Pretend devices](doc:guide:virtual-ports).
