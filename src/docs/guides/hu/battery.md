# Akkumulátor

A hub saját akkumulátorát a `hub.battery` segítségével ellenőrizheted:

```python
import hub

print(hub.battery.percent(), "%")
if hub.battery.charging():
    print("Töltés...")
```

::: api hub.battery.percent

::: api hub.battery.voltage

::: api hub.battery.state

Az értékek körülbelül kétmásodpercenként frissülnek.

![Akkumulátorkijelző, a jelenetszerkesztővel készítve](picture:screens/battery)

## Saját akkumulátorok (haladó)

Ha egy másik akkumulátort magad mérsz, az `lpf2.battery` a feszültségét százalékká tudja alakítani. Lásd: [lpf2.battery](doc:api:lpf2#battery).
