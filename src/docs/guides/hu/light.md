# A hub fénye

A hubon van egy színes fény, a neve `hub.led`.

```python
import hub
from lpf2 import color

hub.led.setColorIdx(color.RED)     # egy elnevezett szín
hub.led.setColor(0, 128, 255)      # keverd ki magad: piros, zöld, kék
hub.led.setColor(0, 0, 0)          # ki
```

::: api lpf2.devices.hub_led.setColor

::: api lpf2.devices.hub_led.setColorIdx

## Színek keverése

A piros, a zöld és a kék is 0-tól (semmi) 255-ig (teljes) állítható:

| Ezt szeretnéd | Ezt használd |
|---|---|
| Piros | `setColor(255, 0, 0)` |
| Zöld | `setColor(0, 255, 0)` |
| Kék | `setColor(0, 0, 255)` |
| Sárga | `setColor(255, 255, 0)` |
| Lila | `setColor(255, 0, 255)` |
| Fehér | `setColor(255, 255, 255)` |

Az összes elnevezett szín itt található: [Színek](doc:api:lpf2.color).

## Villogj!

```python
import hub, time

for i in range(10):
    hub.led.setColor(255, 0, 0)
    time.sleep_ms(200)
    hub.led.setColor(0, 0, 0)
    time.sleep_ms(200)
```

![Tíz villanás blokkokból](picture:blocks/light-blink)
