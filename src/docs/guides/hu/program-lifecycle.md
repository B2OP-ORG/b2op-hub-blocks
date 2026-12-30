# Hogyan futnak a programok

## Semmi sem indul magától

Bekapcsoláskor a hub a menüjét mutatja és vár. Programot csak akkor futtat, ha megnyomod a **Futtatás** gombot a szerkesztőben, vagy kiválasztasz egyet a hub **Run program** menüjében. A `main.py` vagy `boot.py` nevű fájlok bekapcsoláskor *nem* indulnak el — a `main.py` csak azt jelöli, hol kezdődik egy projekt (lásd lent: *Több fájlból álló projektek*).

A képernyő nélküli eszközöknek (például egy generic ESP32-S3 panelnek) nincs menüjük, ezért bekapcsoláskor maguktól indítanak egy programot: azt a fájlt, amelyet ez az eszköz futtat a szerkesztőből legutóbb feltöltött vagy futtatott projektben.

## Az elejétől a végéig

A hub fentről lefelé futtatja a programodat, mint bármelyik Python-szkriptet. Amikor a végére ér, a **Done** feliratot mutatja.

Annak a programnak, amelynek folyamatosan működnie kell — egy körbe-körbe járó robotnak, egy figyelő szenzornak —, ciklus kell:

```python
import hub, time

while True:
    print(hub.imu.pitch)
    time.sleep_ms(10)
```

> **Tipp:** A `while True` ciklusba mindig tegyél egy rövid szünetet, például `time.sleep_ms(10)`. A hub ezekben a szünetekben kezeli a gombnyomásokat, és ilyenkor tudod leállítani a programot.

## Blokkokkal

Egy új blokkfájl két blokkal indul:

- **amikor a program elindul** — egyszer fut le, legelőször. Ide jönnek a kezdő beállítások: jelenet megjelenítése, a mozgásérzékelő nullázása, kezdőértékek beállítása.
- **ismételd örökké** — ezután fut újra és újra, amíg a programot le nem állítják.

![Az „amikor a program elindul” és az „ismételd örökké” blokk, bennük további blokkokkal](picture:blocks/start-forever)

Nem kell mindkettőt használnod: az a program, amelyben csak **amikor a program elindul** van, véget ér, amikor az utolsó blokkja lefutott. Pythonban az **ismételd örökké** egy `while True:` ciklus lesz a program végén. A szerkesztő minden kör végére tesz helyetted egy 10 ms-os szünetet — kivéve, ha a benne lévő utolsó blokk már egy **várj** blokk.

## A képernyő a tiéd

Amíg a programod fut, semmi sem frissíti helyetted a képernyőt. A változások csak akkor látszanak — és a jelenet gombjai csak akkor működnek —, amikor a programod meghívja az `lv.timer_handler()` függvényt. Blokkokban a ciklusok és az **ismételd örökké** ezt minden kör végén megteszik, amint a programod használja a képernyőt. Lásd: [Képernyő](doc:guide:screen).

## Leállítás

- A program végére érve, vagy ezzel a hívással:

::: api hub.exit

- A **középső gombot 2 másodpercig nyomva tartva** — ez mindig leállítja a programot.
- Ha a programod összeomlik, a hub az **Error** feliratot mutatja, a konzol pedig megmondja, mi történt.

## A hub kikapcsolása

Tartsd nyomva a **középső gombot 5 másodpercig**, vagy kódból:

::: api hub.powerOff

## Több fájlból álló projektek

Egy projektben több fájl is lehet. A `main.py` a kezdőpont, és `import`-tal betöltheti a mellette lévő többi fájlt:

```text
robot/
├── main.py      # import drive
└── drive.py
```

Feltöltéskor a projekt a saját mappájába kerül a hub SD-kártyáján. A hubon a **Run program** menü ▶ ikonnal mutatja a projektmappákat: a középső gombbal a projekt indul, a jobb gombbal a mappa nyílik meg.

Ha a projekt hubjai különböző fájlokat futtatnak (ezt a szerkesztőben az **Eszközök** között választod ki), minden hub tudja, melyik fájl az övé: a menüben a középső gomb az adott hub fájlját indítja, a projektben nem szereplő hub pedig a `main.py`-t.

## Háttérben futó dolgok

Néhány dolog anélkül is megtörténik, hogy ellenőrizned kellene:

- A portok és a szenzorok folyamatosan frissítik magukat — csak olvasd ki az értékeket.
- A `hub.buttons.on(...)` hívással regisztrált gombfüggvények a gomb megnyomásakor automatikusan lefutnak, mindegyik a saját szálán. A még futókat a `hub.stop_callbacks()` állítja le; a program végén is leállnak (lásd: [Gombok](doc:guide:buttons)).
- A hangok és videók lejátszódhatnak, miközben a kódod tovább fut (`block=False`).
