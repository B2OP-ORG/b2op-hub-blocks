# Jelenetek

A **jelenet** egy képernyőelrendezés a hub 160 × 128-as képernyőjére, amelyet kód helyett a jelenetszerkesztőben készítesz. Egy projektben annyi jelenet lehet, amennyit csak akarsz: kezdőmenü, játékképernyő, beállítások oldal, …

![Egy jelenet a hub képernyőjén: cím, kételemes menü és egy sáv](picture:screens/menu)

## Jelenet készítése

Kattints jobb gombbal az Intézőben, és válaszd az **Új jelenet (képernyőelrendezés)…** pontot, vagy nyomd meg a **Jelenet létrehozása…** gombot a *Jelenetek* blokk-kategóriában. Adj neki rövid nevet, például `menu`. Kapsz egy `menu.py` fájlt, amely a jelenetszerkesztőben nyílik meg.

![A jelenetszerkesztő: balra az elemek, középen a képernyő, jobbra a tulajdonságok](picture:app/scene-editor)

- Húzz elemeket a sávról a képernyőre (vagy kattints egyre a hozzáadásához).
- Mozgasd őket egérrel vagy a nyílbillentyűkkel (Shift = nagyobb lépések), méretezd át a jobb alsó sarokban lévő fogantyúval, forgasd a jobb felső sarokban lévő kerek fogantyúval (az elem közelében nagy lépések, távolabb kis lépések; a lépéseket a Beállítások › Jelenet és távirányító részben állíthatod be) vagy az Elforgatás tulajdonsággal. Törléshez húzd a sarokban lévő kukába (vagy nyomd meg a Delete billentyűt).
- A szöveget, a színeket, az elemeket és még sok mást jobb oldalt módosíthatod. A bal oldali lista minden elemet mutat; a **Benne** beállítással tehetsz elemeket egy panelen, görgethető dobozon vagy fülön *belülre*.
- Minden elemnek van neve (`label0`, `list0`, …) — így éri el a programod. Nevezd át őket olyanra, ami elárulja, mik, például `title` vagy `speed_bar`.
- Az **Előnézet**ben billentyűzettel kipróbálhatod a jelenetet: a ↑ ↓ a hub fel / le gombja, az Enter a középső, a ← a bal.
- A **Python** azt a kódot mutatja, amelyet a szerkesztő a jelenethez ír.

> **Megjegyzés:** a hub beépített betűtípusaiban nincsenek ékezetes betűk, ezért a jelenetek szövegeiben ékezet nélkül írj.

## Jelenet használata blokkokból

A *Jelenetek* kategóriában vannak a jeleneteid blokkjai: **jelenítsd meg a jelenetet**, **… szövege legyen**, **… értéke legyen**, **amikor … elemet használják** és továbbiak. A képernyő csak akkor frissül (és gombesemények is csak akkor érkeznek), amíg a programod frissíti, ezért:

1. **amikor a program elindul** → **jelenítsd meg a(z)** `menu` **jelenetet**
2. **ismételd örökké** → aminek folyamatosan történnie kell, például **… szövege legyen**. Minden kör egy képernyőfrissítéssel végződik, amelyet a szerkesztő tesz hozzá helyetted.

![Egy jelenet megjelenítése, majd egy sáv értékének beállítása újra és újra](picture:blocks/scene)

Nem kell ez a frissítés egy ciklusban? Tedd bele a **ne frissítsd a képernyőt ebben a ciklusban** blokkot, és használd a **frissítsd a képernyőt** blokkot ott, ahol szeretnéd — lásd: [Képernyő](doc:guide:screen).

## Jelenet használata Pythonból

Egy jelenetfájl egy szokásos Python-modul:

```python
import menu, time
import lvgl as lv

menu.show()
menu.label0.set_text("Szia!")

def picked(index, text):
    print("választva:", text)

menu.on("list0", picked)

while True:
    lv.timer_handler()
    time.sleep_ms(5)
```

A `while True` ciklus az `lv.timer_handler()` hívással kötelező: nélküle a jelenet soha nem jelenik meg, és az `on(...)` visszahívások soha nem futnak le.

Minden elem egy szokásos LVGL-objektum (a `menu.label0` egy `lv.label`), így minden működik rajta, ami az LVGL dokumentációjában szerepel. A modulban ezek is vannak:

| | |
| --- | --- |
| `show()` / `hide()` / `is_shown()` | megjeleníti ezt a jelenetet (minden más eltűnik a képernyőről), és megkapja a gombfókuszt |
| `on(name, cb)` | meghívja a `cb`-t, amikor egy elemet használnak: gomb `cb()`, menülista / görgető / legördülő lista / fülek `cb(index, text)`, csúszka `cb(value)`, jelölőnégyzet / kapcsoló `cb(checked)` |
| `set_items(name, items)` | új lehetőségek egy menülistához, görgetőhöz vagy legördülő listához |
| `selected_index(name)` / `selected_text(name)` | mi van kiválasztva egy menülistában, görgetőben, legördülő listában vagy füles nézetben |
| `set_qr(name, text)` | új szöveg egy QR-kódhoz (ezt használd, ne az `update()`-et: így a kód mérete egész pixel marad) |

Ne szerkeszd a jelenetfájlt a Python-szerkesztőben: a jelenetszerkesztő felülírja.

## A gombok

A hubnak nincs érintőképernyője, ezért a gombokkal mozoghatsz a jeleneten:

- **fel / le** — a fókuszt az előző / következő elemre viszi. Amíg egy görgetőt, csúszkát, legördülő listát vagy görgethető dobozt *szerkesztesz*, helyette annak értékét módosítják vagy görgetik (nyomva tartva ismétlődik).
- **középső** (vagy **jobb**) — megnyomja a fókuszban lévő elemet. Görgetőn, csúszkán, legördülő listán vagy görgethető dobozon elkezdi és befejezi a szerkesztést.
- **bal** — befejezi a szerkesztést.

A középső gomb 2 másodperces nyomva tartása ilyenkor is leállítja a programot. Az **amikor a gombot megnyomják** blokkok is tovább működnek, ezért olyan gombokat válassz hozzájuk, amelyek nem zavarnak.

## Elemek

| A képernyőn | A gombokkal használható |
| --- | --- |
| Felirat, Panel, Vonal, Sáv, Ív, LED, Pörgettyű, Kép (PNG az SD-kártyán), QR-kód, Diagram, Skála, Táblázat, Szövegdoboz | Gomb, Menülista, Görgető, Legördülő lista, Csúszka, Jelölőnégyzet, Kapcsoló, Görgethető doboz, Fülek |

![Néhány elem a hub képernyőjén](picture:screens/widgets)

A hubon csak a 14-es, 16-os és 24-es betűméret létezik. A szerkesztő közel úgy rajzolja az elemeket, ahogy a hub; a valódi mérce maga a hub.
