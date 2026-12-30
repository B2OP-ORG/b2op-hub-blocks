# Portok

A portok a hub aljzatai, amelyekbe LEGO-motorokat, -szenzorokat és -lámpákat dughatsz. A nevük `hub.ports.A`, `hub.ports.B` és így tovább.

## Mi van bedugva?

```python
import hub

port = hub.ports.A
if port.isDeviceConnected():
    print(port.device().name())
else:
    print("Az A porton nincs semmi")
```

::: api lpf2.port.isDeviceConnected

::: api lpf2.port.device

A `device()` által adott objektumnak olyan függvényei vannak, amelyek illenek az adott eszközhöz — lásd: [Motorok](doc:guide:motors) és [Szenzorok](doc:guide:sensors). Akkor is tovább működik, ha kihúzod és visszadugod az eszközt — lásd: [Kihúzás és visszadugás](doc:guide:lego-devices).

## Milyen fajta eszköz ez?

```python
from lpf2 import device_type

if hub.ports.A.getDeviceType() == device_type.TECHNIC_LARGE_LINEAR_MOTOR:
    print("Egy nagy Technic motor!")
```

Az eszközszámok listája itt található: [Eszköztípusok](doc:api:lpf2.device_type).

## Motor hajtása közvetlenül a portról

Motor hajtásához nem kell a `device()` — a port is érti a motorparancsokat:

```python
hub.ports.A.startPower(50)   # fél teljesítmény
```

A mozgatás összes módját lásd: [Motorok](doc:guide:motors).

## Port használata másra

Kapcsolj ki egy portot, és a lábai szabadok lesznek más elektronikához, például egy LED-szalaghoz (lásd a *Neopixel* példát):

::: api lpf2.port.disable

## Egy eszköz felfedezése

Írasd ki mindazt, amit egy port tud:

```python
print(hub.ports.A.getInfoStr())
```

Saját osztály nélküli eszközök értékeit közvetlenül is kiolvashatod:

::: api lpf2.port.getValue
