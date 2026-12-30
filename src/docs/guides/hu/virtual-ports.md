# Szimulált eszközök (haladó)

Az `lpf2.virtual` segítségével Pythonban írhatsz olyan eszközt, amely úgy viselkedik, mint egy igazi LEGO-motor vagy -szenzor. Ez a [LEGO-hub utánzása](doc:guide:pretend-to-be-a-hub) funkcióval együtt hasznos: egy LEGO-alkalmazás azt hiszi, hogy egy LEGO-motorral beszél, de valójában a te kódoddal — ami bármit hajthat.

## 1. Írd le az eszközt

Minden eszköznek egy vagy több *módja* van — az általa jelentett vagy elfogadott értékek fajtái:

```python
import lpf2

d = lpf2.device_descriptor()
v = lpf2.version()
v.major = 1
d.fwVersion = v
d.hwVersion = v

m = lpf2.mode()
m.name = "PWR"
m.min, m.max = -100, 100
m.SImin, m.SImax = -100, 100
m.PCTmin, m.PCTmax = -100, 100
m.format = 0          # egész számok, -128..127
m.dataSets = 1
m.outMapping = 0x01   # parancsokat fogad
d.modes = [m]
```

## 2. Írd meg, mit csinál

```python
class MyMotor(lpf2.virtual.device):
    def startPower(self, pw):
        print("Valaki ennyire állította a teljesítményemet:", pw)
        super().startPower(pw)
```

::: api lpf2.virtual.device.startPower

## 3. Tedd egy portba

::: setup
class MyMotor(lpf2.virtual.device):
    pass
:::
```python
port = lpf2.virtual.port()
motor = MyMotor(d)
port.attachDevice(motor)
```

Most a `port` úgy viselkedik, mint egy igazi port, rajta egy motorral. Az `attachDevice` olyan, mintha bedugnád az eszközt, a `detachDevice` pedig, mintha kihúznád. Szenzorérték jelentése:

::: api lpf2.virtual.device.setModeData

A `port.device()` a szimulált eszközödhöz tartozó szokásos LEGO-eszközobjektumot adja (például egy `basic_motor`-t), nem magát a `motor`-t — használd úgy, mint bármelyik igazi eszközt.

> **Megjegyzés:** csatolás után a port életben tartja az eszközödet, a [hubemuláció](doc:guide:pretend-to-be-a-hub) pedig a csatolt portokat. Az alosztályod függvényei (mint a fenti `startPower`) csak addig futnak, amíg az objektuma létezik, ezért ha objektumokat hozol létre anélkül, hogy azonnal csatolnád őket, tartsd őket változókban.
