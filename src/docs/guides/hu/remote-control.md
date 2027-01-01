# Más LEGO-hubok vezérlése

A hubod Bluetooth-on csatlakozhat egy másik LEGO-hubhoz — Powered Up hubhoz, Technic Control+ hubhoz, BOOST Move hubhoz és másokhoz —, és úgy használhatja a motorjait és szenzorait, mintha a saját hubjába lennének dugva.

> Csak motorokat hajtanál, és gombokra meg szenzorokra reagálnál? [Az egyszerű módhoz](doc:guide:simple-hub) kevesebb kód kell.

## Csatlakozás

```python
import lpf2, time

other = lpf2.hub()
other.init()                     # keresés indítása

while not other.isConnected():   # most kapcsold be a másik hubot
    time.sleep_ms(10)
while not other.infoReady():
    time.sleep_ms(10)

print("Csatlakozva:", other.getName())
```

::: api lpf2.hub.init

::: api lpf2.hub.infoReady

## A portjai használata

```python
port = other.getPort(lpf2.port_num.poweredup.A)
if port is not None:
    port.startPower(50)
```

::: api lpf2.hub.getPort

A portszámok a hub fajtájától függenek — lásd: [Portszámok](doc:api:lpf2.port_num).

A hub minden Bluetooth-munkát a háttérben végez: nem kell `update()`-et hívnod.

## Ha megszakad a kapcsolat

A portot (és a `port.device()` által adott eszközöket) nyugodtan megtarthatod, ameddig csak akarod. Amíg a Bluetooth-kapcsolat nem él, a porton nem látszik eszköz, és az eszközei csendben nem csinálnak semmit. Amikor a másik hub ugyanazokkal az eszközökkel újracsatlakozik, ugyanazok az objektumok újra működnek — nem kell újra elkérned őket.

## Továbbiak

```python
print(other.getHubType())          # lásd: lpf2.hub_type
other.setName("Train 1")           # átnevezés
other.shutDownHub()                # kikapcsolás
```

A *Remote* példa (a **Példák** között) egy teljes programot mutat.
