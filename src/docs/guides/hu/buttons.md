# Gombok

A hubon öt gomb van: **fel**, **le**, **bal**, **jobb** és **középső**.

## Le van most nyomva egy gomb?

```python
import hub, time

while True:
    if hub.buttons.left():
        print("a bal le van nyomva")
    time.sleep_ms(20)
```

Minden gombhoz tartozik egy függvény: `hub.buttons.center()`, `up()`, `down()`, `left()` és `right()`. Mindegyik `True`, amíg a gomb le van nyomva.

## Csinálj valamit, amikor megnyomnak egy gombot

A hub minden gombnyomáskor meghívhatja a függvényedet:

```python
import hub, time

@hub.buttons.on("left")
def left_pressed():
    print("<--")

@hub.buttons.on("right")
def right_pressed():
    print("-->")

while True:          # a program fusson tovább
    time.sleep_ms(50)
```

![Blokkokból: egy blokksor a bal gombhoz, egy a jobb gombhoz](picture:blocks/button-pressed)

::: api hub.buttons.on

::: api hub.buttons.off

## A gombfüggvények egymás mellett futnak

Minden gombnyomás a saját szálán futtatja a függvényedet, a programod többi részével egy időben. Egy lassú függvény soha nem tartja fel a fő ciklusodat vagy a többi gombot. Ha a függvény befejeződése előtt újra megnyomod a gombot, egy második példány indul az első mellett.

Mivel egyszerre futnak, a gombfüggvények közösen használják a programod változóit. Ha kettő ugyanazt a változót módosítja, használj zárat a `_thread.allocate_lock()` segítségével, hogy ne zavarják egymást.

## A még futó gombfüggvények leállítása

A `hub.stop_callbacks()` minden még futó gombfüggvényt leállít. Mindegyik a következő soránál áll meg, vagy azonnal, ha éppen `time.sleep_ms`-ben vár. A függvényeid regisztrálva maradnak, így a következő gombnyomás újra futtatja őket.

```python
import hub, time

@hub.buttons.on("up")
def ticker():
    n = 0
    while True:          # leállításig fut
        print("tikk", n)
        n += 1
        time.sleep_ms(500)

@hub.buttons.on("down")
def stop_all():
    stopped = hub.stop_callbacks()
    print("leállítva:", stopped)

while True:
    time.sleep_ms(50)
```

Gombfüggvényen belülről hívva az összes *többit* állítja le. Amikor a programod véget ér, a hub magától leállítja a megmaradtakat. Blokkokban a Hub kategória **állítsd le az összes gombszkriptet** blokkját használd.

A *Button threads* példa ezt működés közben mutatja.

::: api hub.stop_callbacks

## A középső gomb különleges nyomva tartásai

- **2 másodperc** — leállítja a futó programot.
- **5 másodperc** — kikapcsolja a hubot.

A programod ezeket nem tudja megakadályozni, így mindig ki tudsz lépni.
