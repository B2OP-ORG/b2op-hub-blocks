# Távirányító

Építs vezérlőpultot a programodhoz: csúszkák, kapcsolók, gombok, joystick, szövegdoboz — és kijelzők, lámpák és mérők, amelyek a programod által visszaküldött értékeket mutatják. USB-n és Bluetooth-on is működik, és 1.2-es vagy újabb protokollú hub firmware kell hozzá.

## A távirányító elkészítése

Kattints az Intéző menüjében az *Új távirányító* (vagy *Távirányító megnyitása*) pontra. Ez a projekt `controller.remote` fájlját saját fülön nyitja meg.

![A távirányító szerkesztője: vezérlők és kijelzők a vásznon](picture:app/remote-controller)

- Húzz egy vezérlőt vagy kijelzőt a sávról a vászonra (vagy kattints rá, hogy a többi alá kerüljön).
- Húzd az elemeket a mozgatásukhoz; a kijelölt elem sarkában lévő kis négyzetet húzva átméretezheted. A nyílbillentyűk finoman mozgatnak, a Delete töröl.
- Jelölj ki egy elemet, hogy beállítsd a **nevét**, az **azonosítóját** és a lehetőségeit (tartomány, típus, szín, …). A panel azt a Python-kódot is mutatja, amely használja.
- Több hely kell? Ejts egy elemet a vászon szélén túlra: a vászon megnő mögötte, így odagörgethetsz, és tovább húzhatod.
- Mozgás: húzás a középső egérgombbal, a **Szóköz** nyomva tartása és húzás, vagy a görgetősávok. Érintőképernyőn két ujjal húzd. Az egérgörgő nem görgeti a vásznat; a **Ctrl**-lal nagyít.
- Nagyítás: **Ctrl** + egérgörgő (vagy csippentés érintőpadon vagy érintőképernyőn), **Ctrl +** / **Ctrl −** / **Ctrl 0**, vagy a fül eszköztárának jobb oldalán lévő gombok. Az **Igazítás** minden elemet a bal felső sarokba visz, és úgy nagyít, hogy kitöltsék a nézetet, a vásznat pedig a legkisebb méretére vágja. A nagyítást a szerkesztő ezen a gépen megjegyzi.

A **vezérlők** olyan értékek, amelyeket a programod olvas (és módosíthat is). A **kijelzők** a programod által küldött értékeket mutatják. A vezérlők és a kijelzők közös neveket és azonosítókat használnak: minden elemnek olyan név és azonosító kell, amelyet más elem nem használ. Az ütköző elemek pirossal vannak jelölve.

A távirányító a projekttel együtt mentődik, és a többi fájllal együtt feltöltődik a hubra.

## Előnézet

Nyomd meg az **Előnézet** gombot, hogy úgy lásd a távirányítót, ahogy futás közben kinéz. A vezérlők mozognak, de semmi sem megy el, és hub sem kell hozzá. A kijelzők mintaértékeket mutatnak. A **Szerkesztés** gombbal léphetsz vissza.

## Futtatás

Nyomd meg a **Futtatás** gombot (a szerkesztő jobb felső sarkában, a fájlfülek mellett). Mielőtt a program elindul, a szerkesztő elmondja a hubnak a projekt távirányítóinak összes vezérlőjét, így a programod már az első sorától látja a kezdőértékeiket. Amíg egy program fut, a távirányító fül magától futtató módra vált: mozgasd a vezérlőket — a programod azonnal látja az új értékeket.

Futás közben másik fülekre is válthatsz. Az elrendezés módosításához nyomd meg a **Leállítás** gombot: amikor a program véget ér (akkor is, ha magától ér véget), a távirányító visszaáll szerkesztő módba. Az **Újratöltés** (a Futtatás mellett) leállítja és újra elindítja a programot; a vezérlők megtartják jelenlegi értéküket (az a vezérlő, amelynek értékfajtája megváltozott, elölről kezd).

Egy másképp elindított program (a hub fájljai közül, vagy amely már futott, amikor csatlakoztál) akkor kapja meg a vezérlőket, amikor a szerkesztő látja, hogy fut.

### Több hub

Ha egy projekt több hubon fut (lásd: [Több hub](doc:guide:getting-started)), minden hub saját példányt kap a vezérlőkből: ha az egyik hubhoz tartozó csúszkát mozgatod, a többi nem változik, a kijelzők pedig azt mutatják, amit az adott hub programja küldött. Ha egy távirányító egynél több hubon él, az eszköztárában megjelennek a hubok nevével ellátott gombok, amelyekkel válthatsz közöttük.

Ha a projekt hubjai különböző fájlokat futtatnak, minden hubnak saját távirányítót adhatsz: ne jelölj ki semmit a távirányítóban, majd a **Használja** résznél pipáld ki azokat a fájlokat, amelyeket futtató hubok megkapják (alapértelmezés: *Minden hub*).

## Blokkokkal

A **Távirányító** kategóriában minden vezérlőhöz van egy blokk (`távirányító speed`), és minden kijelzőhöz és vezérlőhöz egy beállító blokk (`távirányító level legyen …`). A **Távirányító-név létrehozása…** gombbal a blokkok elhagyása nélkül adhatsz hozzá új vezérlőt vagy kijelzőt — ez bekerül a távirányítóba.

![Egy motor, amely a speed nevű csúszkát követi](picture:blocks/remote)

Egy program használhat olyan nevet is, amely nincs a távirányítóban (például miután egy elemet töröltek). A blokk megtartja, és figyelmeztetést mutat.

## Vezérlő kiolvasása Pythonban

Minden vezérlőnek van neve. Olvasd ki a `remote.<név>` alakkal — a szerkesztő ismeri a távirányítód vezérlőinek nevét és típusát:

```python
import hub, remote, time

while True:
    hub.ports.A.startPower(remote.speed)   # 0, amíg az alkalmazás nem küld értéket
    time.sleep_ms(20)
```

Azok a vezérlők, amelyeket az alkalmazás nem állított be, `0`-t adnak. A `remote.get()` segítségével más kezdőértéket választhatsz:

```python
gain = remote.get("gain", 1.0)
```

::: api remote.get

::: api remote.items

## Megállás, ha az alkalmazás eltűnik

Amikor az alkalmazás lecsatlakozik, minden általa küldött érték visszaáll a kezdőértékére (`0`, `0.0`, `False` vagy `""`), így egy `remote.speed` által hajtott robot magától megáll.

Ha akkor is meg akarsz állni, amikor az alkalmazás még csatlakozik, de már nem küld adatot, nézd meg, milyen régi egy érték:

```python
age = remote.age_ms("speed")
if age is None or age > 500:
    hub.ports.A.startPower(0)
```

::: api remote.age_ms

## Értékek küldése egy kijelzőre

Minden értékről egyszer szólj az alkalmazásnak — a kijelző nevével —, aztán küldd, amilyen gyakran csak akarod. Az azonosítót te választod; a távirányító minden kijelzőnél mutatja, melyiket használná:

```python
import hub, remote, time

remote.create_message(0, "battery", remote.INT)

while True:
    remote.send(0, hub.battery.percent())
    time.sleep_ms(200)
```

Amikor a programod véget ér, az üzenetei törlődnek, és az alkalmazás elfelejti őket.

Olyan azonosítókat válassz, amelyeket egyik vezérlő sem használ: a vezérlők és a kijelzők egy közös azonosítókészleten osztoznak.

::: api remote.create_message

::: api remote.send

## Vezérlő módosítása a programból

A `remote.send()` egy vezérlő azonosítójával is működik. A vezérlő a programod számára megváltozik, a szerkesztőben lévő távirányító pedig az új értékre mozdul — például hogy egy csúszkát visszaállíts 0-ra, amikor megnyomnak egy gombot a hubon:

```python
import hub, remote

@hub.buttons.on("down")
def brake():
    remote.send(0, 0)          # a "speed" azonosítója 0 a távirányítóban
```

A távirányító kijelöléskor mutatja minden vezérlő azonosítóját (és ezt a sort). Ha újra mozgatod a vezérlőt, az értékedet felülírja — az nyer, aki utoljára módosítja.

A `remote.send()` `ValueError` hibát dob, amíg az alkalmazás nem állította be a vezérlőt (például ha nincs csatlakoztatott alkalmazás). Blokkokban a `távirányító speed legyen …` ezt elintézi helyetted.
