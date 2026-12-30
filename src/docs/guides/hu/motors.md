# Motorok

A motort a portján keresztül (`hub.ports.A.startPower(50)`) vagy az eszközén keresztül (`hub.ports.A.device().startPower(50)`) is hajthatod — mindkettő ugyanúgy működik.

**A sebesség és a teljesítmény -100 és 100 között van.** Az előjel adja az irányt, a `0` megállít.

## Csak menj

Minden motorral működik, az egyszerű vonatmotorokkal is:

::: api lpf2.port.startPower

```python
import hub, time

hub.ports.A.startPower(60)    # előre
time.sleep(2)
hub.ports.A.startPower(-60)   # hátra
time.sleep(2)
hub.ports.A.startPower(0)     # állj
```

![Ugyanez blokkokból: a motor előre forog, aztán hátra, majd megáll](picture:blocks/motor-run)

## Forgásérzékelős motorok

A Technic és BOOST motorok tudják, mennyit fordultak, ezért többre is képesek.

### Állandó sebesség

::: api lpf2.port.startSpeed

### Forgás egy ideig

::: api lpf2.port.startSpeedForTime

```python
hub.ports.A.startSpeedForTime(2000, 50)    # 2 másodperc 50-es sebességgel
```

### Pontos elfordulás

::: api lpf2.port.startSpeedForDegrees

```python
hub.ports.A.startSpeedForDegrees(360, 40)     # egy teljes fordulat
hub.ports.A.startSpeedForDegrees(90, -40)     # negyed fordulat vissza
```

![Ugyanez blokkokból: egy teljes fordulat, aztán negyed fordulat vissza](picture:blocks/motor-turn)

### Pozícióba állás

::: api lpf2.port.presetEncoder

::: api lpf2.port.gotoAbsPosition

```python
m = hub.ports.A
m.presetEncoder(0)                  # itt a 0
m.gotoAbsPosition(180, 40, endState=126)
```

## Hogyan áll meg

Az `endState` beállítás mondja meg, mi történik egy mozgás végén:

| endState | Mi történik |
|---|---|
| `0` | Kifutás — a motor szabadon lelassul |
| `127` | Fékezés — gyorsan megáll |
| `126` | Tartás — megáll és a helyén marad |

## Lágy indulás és megállás

A motor finoman gyorsuljon és lassuljon:

```python
m = hub.ports.A
m.setAccTime(500, 1)       # 500 ms alatt gyorsul fel, 1-es hely
m.setDecTime(500, 2)       # 500 ms alatt lassul le, 2-es hely
m.startSpeed(100, useProfile=0x21)
```

Minden LEGO-motortípushoz vannak hangolási előbeállítások a [motor_setting](doc:api:lpf2#motor_setting) részben (haladó).
