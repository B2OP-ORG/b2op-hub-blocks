# Power Functions motorok (infravörös)

A Power Functions a LEGO Powered Up előtti motorrendszere. Az infravörös vevőjén egy piros és egy kék kimenet van a motoroknak. Egy infravörös LED-del a hubod ugyanúgy vezérelheti, mint a LEGO-távirányító.

## Mi kell hozzá

- Egy Power Functions infravörös vevő az elemtartójával és a motorokkal.
- Egy infravörös (IR) LED és egy ellenállás, egy szabad láb és a GND közé kötve.

Ha a hubodon nincs szabad láb, használd egy olyan port lábát, amelybe semmi sincs dugva, mint lent: a LED az F port ID1 lába és a GND közé kerül. A lábnak magához az ESP32-höz kell tartoznia, nem egy I/O-chiphez (ez jelenleg csak az E és az F portra igaz).

## Motor hajtása

Állítsd a vevő kapcsolóját 1-re, és irányítsd rá a LED-et:

```python
import hub, lpf2, time

hub.ports.F.disable()     # felszabadítja az F port lábait
ir = lpf2.power_functions(hub.board.PORT_F_ID1_PIN)

ir.setSpeed(ir.RED, 50)
time.sleep(2)
ir.setSpeed(ir.RED, ir.BRAKE)
```

::: api lpf2.power_functions.setSpeed

> **Vigyázz:** a vevő a program vége után is megtartja az utolsó sebességet. A végén mindig állítsd meg a motorokat.

Ha a kapcsoló más számon áll, add meg a csatornát, amely **eggyel kisebb**: az `lpf2.power_functions(hub.board.PORT_F_ID1_PIN, 2)` a kapcsoló 3-as állásához való.

## Lépésenként

```python
ir.increment(ir.BLUE)     # egy fokozattal gyorsabban
ir.decrement(ir.BLUE)     # egy fokozattal lassabban, aztán hátrafelé
```

## Mindkét motor egyszerre

::: api lpf2.power_functions.setSpeeds

```python
for i in range(10):
    ir.setSpeeds(60, -60)     # küldd újra és újra
```

## Jó tudni

- Minden parancs körülbelül fél másodpercig tart, ezért gyors reakciókhoz nem való.
- A vevő sosem válaszol: a programod nem tudhatja, hogy egy parancs megérkezett-e. Ha semmi sem történik, ellenőrizd a kapcsolót, és hogy merre néz a LED.

A *Power functions* példa (a **Példák** között) a hub gombjaival vezérel két motort.
