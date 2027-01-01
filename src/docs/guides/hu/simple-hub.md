# LEGO-hubok és távirányítók egyszerűen

Az `lpf2.simple_hub` Bluetooth-on összeköti a hubodat egy LEGO-hubbal vagy egy Powered Up távirányítóval. Magától megtalálja a motorokat, lámpákat és szenzorokat, és újracsatlakozik, ha megszakadt a kapcsolat.

## Motor hajtása

Dugj egy motort a LEGO-hub bármelyik portjába, futtasd ezt, és kapcsold be a LEGO-hubot:

```python
import lpf2, time

train = lpf2.simple_hub()

if train.connect():
    train.setLedColor(lpf2.color.GREEN)
    train.setMotor(50)
    time.sleep(3)
    train.setMotor(0)
else:
    print("Nem találtam hubot")
```

::: api lpf2.simple_hub.connect

::: api lpf2.simple_hub.setMotor

Ha több motor van, mondd meg, melyikre gondolsz: `train.setMotor(lpf2.port_num.poweredup.B, 50)`. A portszámok a hub fajtájától függenek — lásd: [Portszámok](doc:api:lpf2.port_num).

## Minden a háttérben fut

A keresés, a csatlakozás és a küldés is a háttérben történik, ahogy a saját portjaidnál: nem kell `update()`-et hívnod. A programodnak csak futnia kell, például egy `time.sleep_ms()`-t tartalmazó ciklusban.

## Távirányító használata

A LEGO-távirányítónak két oldala van, mindkettőn három [gombbal](doc:api:lpf2#_button): `up` (+), `stop` (piros) és `down` (-). Használj egy `simple_hub` objektumot a vonathoz és egyet a távirányítóhoz:

```python
import lpf2, time

train = lpf2.simple_hub()
remote = lpf2.simple_hub(lpf2.hub_type.POWERED_UP_REMOTE)

left = remote.remoteButtons(lpf2.port_num.poweredupremote.LEFT)
left.up.onPressed(lambda: train.setMotor(50))
left.down.onPressed(lambda: train.setMotor(-50))
left.stop.onPressed(lambda: train.setMotor(0))

try:
    while True:
        time.sleep_ms(100)     # közben hívja meg a függvényeidet
finally:
    train.setMotor(0)     # akkor is lefut, ha leállítod a programot
```

A vonatot és a távirányítót bármilyen sorrendben bekapcsolhatod.

A távirányító a saját hubod motorjait is hajthatja: ilyenkor a függvényben a `hub.ports.A.startPower(80)` hívást használd.

## Reagálás a szenzorokra

```python
import lpf2, time

lego = lpf2.simple_hub()
lego.onDistanceChanged(lambda distance: print("Távolság:", distance))
lego.onTiltChanged(lambda x, y: print("Dőlés:", x, y))
lego.onButtonPressed(lambda: print("Gomb lenyomva"))

while True:
    time.sleep_ms(50)
```

::: api lpf2.simple_hub.onDistanceChanged

::: api lpf2.simple_hub.onTiltChanged

A függvényeidet a hub akkor hívja meg, amikor a program várakozik, vagy két lépése között. Legyenek rövidek: a program és a többi függvényed megvárja őket.

## Ha megszakad a kapcsolat

A hub a háttérben megkeresi, és újracsatlakozik. A programod közben fut tovább.

> **Vigyázz:** a motor utolsó teljesítménye megmarad, ezért újracsatlakozás után **a motor újra elindul**. Ha ezt nem szeretnéd, állítsd 0-ra, amíg a hub nincs csatlakozva:

```python
if not train.isConnected():
    train.setMotor(0)
```

## Ha többre van szükséged

A `train.hub()` a teljes [LEGO-hub objektumot](doc:guide:remote-control) adja vissza, például a hub nevének kiolvasásához vagy egy motor pozícióba állításához.

A WeDo 2.0 hubok nem működnek. A WeDo 2.0 motorok és szenzorok igen, ha Powered Up hubba dugod őket.

Teljes programok a **Példák** között: *Simple button motor*, *Simple local motor*, *Simple sensors* és *Simple train remote*.
