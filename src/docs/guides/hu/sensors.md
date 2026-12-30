# Szenzorok

A szenzort a portjáról kérd el: `dev = hub.ports.B.device()`, aztán használd a függvényeit.

## Technic színszenzor

::: setup
sensor: lpf2.devices.color_sensor
:::
```python
import hub, time
from lpf2 import color

sensor = hub.ports.B.device()
while True:
    if sensor.getColorIdx() == color.RED:
        print("Piros!")
    print("fény:", sensor.getReflectivity())
    time.sleep_ms(100)
```

![Egy szín figyelése blokkokból](picture:blocks/sensor-color)

::: api lpf2.devices.color_sensor.getColorIdx

::: api lpf2.devices.color_sensor.getReflectivity

::: api lpf2.devices.color_sensor.getRGB

::: api lpf2.devices.color_sensor.getHSV

::: api lpf2.devices.color_sensor.setLight

## Technic távolságszenzor

::: setup
sensor: lpf2.devices.distance_sensor
:::
```python
sensor = hub.ports.D.device()
cm = sensor.getDistance()
sensor.setLight(100, 100, 0, 0)   # a felső „szemöldökök” felkapcsolása
```

::: api lpf2.devices.distance_sensor.getDistance

::: api lpf2.devices.distance_sensor.setLight

## BOOST szín- és távolságszenzor

::: setup
sensor: lpf2.devices.color_distance_sensor
:::
```python
sensor = hub.ports.C.device()
print(sensor.getColorIdx(), sensor.getDistance())
sensor.setLedColor(color.BLUE)
```

::: api lpf2.devices.color_distance_sensor.getDistance

::: api lpf2.devices.color_distance_sensor.getAmbientLight

## A hub saját szenzorai

A `hub.accelerometer` és a `hub.gyro` úgy működik, mint a bedugható szenzorok:

```python
print(hub.accelerometer.getZ())   # kb. 1000, ha laposan fekszik
print(hub.gyro.getZ())            # forgási sebesség
```

A dőlésszögekhez a [mozgásérzékelő](doc:guide:motion-sensor) egyszerűbb.

## Bármilyen más szenzor

Saját osztály nélküli eszköz értékeit közvetlenül a portról olvashatod:

::: api lpf2.port.getValue
