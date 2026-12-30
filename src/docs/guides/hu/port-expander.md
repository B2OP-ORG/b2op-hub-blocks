# Portbővítő

A portbővítő egy portba csatlakozik, és négy újabbat ad.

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

A bővítő minden portja ugyanúgy működik, mint a `hub.ports.A`. Az *Expander* példa (a **Példák** között) többet is mutat.

## A bővítő kihúzása

A bővítő portját és eszközeit nyugodtan tárolhatod változókban, ameddig csak akarod — követik a bővítőt:

- **A bővítőt kihúzod** — a portjain nem látszik eszköz, a rajtuk lévő eszközök csendben nem csinálnak semmit.
- **A bővítőt visszadugod** — ugyanaz a bővítő, ugyanazok a portok és eszközök újra működnek.
- **A bővítő helyére mást dugsz** — a portjai végleg csendben maradnak.

Az *Expander replug* példa ezt egy motorral mutatja be.

## Saját bővítő készítése (haladó)

Készíthetsz **szimulált** bővítőt is, amely több portot egyesít egybe — például hogy egy másik LEGO-hubnak több portot adj. Lásd: [lpf2.port_expander](doc:api:lpf2.port_expander) és [Szimulált eszközök](doc:guide:virtual-ports).
