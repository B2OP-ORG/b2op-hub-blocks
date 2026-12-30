# Színek és más számlisták

Néhány modul csak elnevezett számok listája, hogy ne kelljen fejben tartanod őket.

## Színek

::: setup
sensor = hub.ports.B.device(lpf2.devices.color_sensor)
:::
```python
from lpf2 import color

hub.led.setColorIdx(color.GREEN)
if sensor.getColorIdx() == color.YELLOW:
    print("Sárga!")
```

Teljes lista: [Színek](doc:api:lpf2.color).

## Eszköztípusok

Milyen eszköz van bedugva:

```python
from lpf2 import device_type

if hub.ports.A.getDeviceType() == device_type.TECHNIC_DISTANCE_SENSOR:
    print("Távolságszenzor az A porton")
```

Teljes lista: [Eszköztípusok](doc:api:lpf2.device_type).

## Más LEGO-hubokhoz

Amikor [egy másik hubhoz csatlakozol](doc:guide:remote-control):

- [Portszámok](doc:api:lpf2.port_num) — pl. `lpf2.port_num.poweredup.A`
- [Hubtípusok](doc:api:lpf2.hub_type) — milyen fajta hub
- [Hub tulajdonságai](doc:api:lpf2.hub_property) — adatok, amelyeket lekérdezhetsz tőle
- [Akkumulátortípusok](doc:api:lpf2.battery_type)

## LEGO-hub utánzásához

Amikor [a hubod LEGO-hubként viselkedik](doc:guide:pretend-to-be-a-hub):

- [Gombállapotok](doc:api:lpf2.button_state)
- [Riasztások](doc:api:lpf2.alerts)
