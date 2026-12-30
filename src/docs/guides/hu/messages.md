# Üzenetek hubok között

A hubok rövid üzeneteket küldhetnek egymásnak rádión: az egyik robot azt mondja, `"go"`, a többi elindul. A szerkesztő csatlakoztatása nélkül is működik.

Blokkokban az **Üzenetek** kategóriát használd, Pythonban a `hub.net` modult.

## Üzenet küldése

```python
import hub

hub.net.send("go")                 # a projekt minden többi hubjának
hub.net.send("speed", 50)          # értékkel
hub.net.send("stop", to="Bolt")    # csak a „Bolt” nevű hubnak
```

Az üzenetnek van **neve** (például `"go"`, legfeljebb 32 betű), és ha szeretnéd, **értéke** is: egy szám, egy szöveg (legfeljebb 128 betű), vagy `True` / `False`.

::: api hub.net.send

## Csinálj valamit, amikor üzenet érkezik

```python
import hub, time

@hub.net.on("go")
def go(value, sender):
    print(sender, "azt üzeni: go, értéke", value)

while True:          # a program fusson tovább
    time.sleep_ms(50)
```

A függvény megkapja az üzenet értékét és a küldő hub nevét. Ahogy a gombfüggvények, ez is saját szálon fut, miközben a program többi része megy tovább. Blokkokban az **üzenet értéke** és a **küldő hub** blokkot az **amikor megkapom az üzenetet** blokkba tedd.

![Blokkokból: a „go” elküldése az 50 értékkel, és ami a „go” érkezésekor történik](picture:blocks/message)

::: api hub.net.on

## Üzenet ellenőrzése vagy kivárása

```python
import hub, time

hub.net.wait("ready")              # vár, amíg megjön a „ready”
print("kész!")

while True:
    if hub.net.received("go"):     # minden új „go” után egyszer True
        print("go", hub.net.last("go"))
    time.sleep_ms(20)
```

::: api hub.net.received

::: api hub.net.last

::: api hub.net.wait

## Mely hubok hallják az üzenetet?

- Csak azok a hubok, amelyek **ugyanannak a projektnek** egy fájlját futtatják. Az **Eszközök** között add meg minden hubnak a fájlját, majd nyomd meg a **Futtatás** gombot (vagy indítsd a projektet a hub menüjéből, vagy hagyd, hogy a képernyő nélküli hub magától elindítsa).
- Egy hub sosem kapja meg a saját üzeneteit.
- A `to=` a hub nevét használja. A hubokat az **Eszközök** között nevezheted át; a `hub.net.name()` megmondja a hubnak a saját nevét.
- Egy hub csak akkor figyel, ha fut a programja, és az már egyszer használta a `hub.net`-et. Az előtte küldött üzenetek elvesznek, ezért egy hub előbb mondja, hogy `"ready"`, mielőtt a többiek üzenni kezdenek neki.
- A rádióüzenetek néha elveszhetnek. A fontosakat küldd el újra, vagy várj válaszra.

Ha a szerkesztő csatlakoztatva van, a konzol mutat minden üzenetet, amelyet egy hub küld (`→`) vagy kap (`←`).

::: api hub.net.name
