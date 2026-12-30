# LEGO-eszközök

A LEGO Powered Up motorok, szenzorok és lámpák a hub [portjaiba](doc:guide:ports) csatlakoznak. Az `lpf2` modullal beszélhetsz velük.

## Három lépés

1. **Keresd meg a portot**: `port = hub.ports.A`
2. **Nézd meg, van-e rajta valami**: `port.isDeviceConnected()`
3. **Kérd el az eszközt**: `dev = port.device()` — és használd a függvényeit.

```python
import hub, time

port = hub.ports.A
while not port.isDeviceConnected():
    print("Dugj valamit az A portba...")
    time.sleep(1)

dev = port.device()
print("Megtaláltam:", dev.name())
```

## Milyen fajta eszközt kaptam?

A `device()` olyan objektumot ad, amely illik ahhoz, ami be van dugva:

| Bedugva | Ezt kapod | Útmutató |
|---|---|---|
| Technic / BOOST motor | [encoder_motor](doc:api:lpf2.devices#encoder_motor) | [Motorok](doc:guide:motors) |
| Vonatmotor vagy egyszerű motor | [basic_motor](doc:api:lpf2.devices#basic_motor) | [Motorok](doc:guide:motors) |
| Technic színszenzor | [color_sensor](doc:api:lpf2.devices#color_sensor) | [Szenzorok](doc:guide:sensors) |
| Technic távolságszenzor | [distance_sensor](doc:api:lpf2.devices#distance_sensor) | [Szenzorok](doc:guide:sensors) |
| BOOST szín- és távolságszenzor | [color_distance_sensor](doc:api:lpf2.devices#color_distance_sensor) | [Szenzorok](doc:guide:sensors) |
| Portbővítő | [port_expander](doc:api:lpf2.devices#port_expander) | [Portbővítő](doc:guide:port-expander) |

Kódban az `isinstance` segítségével ellenőrizheted:

```python
from lpf2 import devices

dev = hub.ports.A.device()
if isinstance(dev, devices.encoder_motor):
    dev.startSpeed(50)
```

## A frissítés magától történik

A hub másodpercenként sokszor frissíti az összes portot. A programod bármikor kiolvashatja a legfrissebb értékeket.

## Kihúzás és visszadugás

Egy eszközobjektum követi a portját, ezért a `device()`-t elég egyszer meghívni:

- **Kihúzva** — az objektum csendben nem csinál semmit. A parancsokat figyelmen kívül hagyja, a mért értékek `0`-t adnak. Nincs hiba. (A `port.device()` közben `None`-t ad.)
- **Visszadugva** ugyanolyan fajta eszközzel — akár egy másik, ugyanolyan fajta motorral — **ugyanaz az objektum** újra működik.
- **Más fajta eszközt** dugsz be (mondjuk szenzort oda, ahol a motor volt) — a régi objektum végleg csendben marad. Hívd meg újra a `device()`-t az újért.

::: setup
motor: lpf2.devices.basic_motor
:::
```python
motor = hub.ports.A.device()
while True:
    motor.startPower(50)   # kihúzva figyelmen kívül marad, visszadugás után fut
    time.sleep_ms(100)
```

A `port.isDeviceConnected()` megmondja, hogy éppen be van-e dugva. A *Motor replug* példa (a **Példák** között) egy teljes programot mutat.

## Kérj egy bizonyos fajta eszközt

Adj át egy osztályt a `device()`-nek, és egy ehhez a fajta eszközhöz tartozó objektumot kapsz, bármi legyen is most bedugva:

```python
from lpf2 import devices

motor = hub.ports.A.device(devices.encoder_motor)
while True:
    motor.startSpeed(50)   # csak akkor fut, ha enkóderes motor van az A porton
    time.sleep_ms(100)
```

Mindig ezt az osztályt kapod vissza, soha nem `None`-t. Akkor működik, ha ilyen fajta eszköz van bedugva, egyébként csendben nem csinál semmit — ha még nincs bedugva semmi, ha kihúzták, vagy ha más fajta eszköz van ott. Dugd be a megfelelő fajtát, akár miután más volt ott, és ugyanaz az objektum újra működik. A blokkokkal készült programok ezt használják, így egy rossz eszköz soha nem állítja le őket. A *Typed device handle* példa ezt mutatja be.

## Régebbi motorok (EV3)

A LEGO MINDSTORMS EV3 motorok nem mondják meg a hubnak, mik ők. Ezt magad mondd meg a portnak:

::: api lpf2.local.port.forceDeviceType
