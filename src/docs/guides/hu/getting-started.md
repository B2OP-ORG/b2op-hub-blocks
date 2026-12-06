# Első lépések

A hubod **Python**-programokat futtat. A programot itt, a szerkesztőben írod meg, elküldöd a hubra, a hub pedig azt teszi, amit a program mond: motorokat forgat, szenzorokat olvas, világít, hangokat ad ki.

## Az első programod

```python
import hub
import time

hub.led.setColor(0, 255, 0)   # zöld fény
time.sleep(1)                 # várj egy másodpercet
hub.led.setColor(255, 0, 0)   # piros fény
```

Csatlakoztasd a hubot (oldalsáv → **Eszközök** → **Csatlakozás**), majd nyomd meg a **Futtatás** gombot a szerkesztő jobb felső sarkában. A fény zöld lesz, aztán piros, és a program véget ér.

Inkább blokkokkal dolgoznál? Egy új blokkfájlban van egy **amikor a program elindul** blokk (egyszer fut le) és egy **ismételd örökké** blokk (utána újra és újra lefut). Pattintsd beléjük a blokkokat, és ugyanígy nyomd meg a **Futtatás** gombot.

## Két modul (majdnem) mindent elintéz

- **`hub`** — minden, ami a hubba be van építve: [portok](doc:guide:ports), [fény](doc:guide:light), [gombok](doc:guide:buttons), [mozgásérzékelő](doc:guide:motion-sensor), [képernyő](doc:guide:screen), [hang](doc:guide:sound) és [akkumulátor](doc:guide:battery).
- **`lpf2`** — a LEGO-oldal: [motorok](doc:guide:motors), [szenzorok](doc:guide:sensors), [színek](doc:guide:colors-and-constants), sőt [más LEGO-hubok](doc:guide:remote-control) is.

## Nézd meg, mi van bedugva

Dugj egy LEGO-motort vagy -szenzort az A portba, és futtasd ezt:

```python
import hub, time

port = hub.ports.A
while True:
    if port.isDeviceConnected():
        print("Ezt látom:", port.device().name())
    time.sleep_ms(500)
```

A kimenet a szerkesztő alján, a **Konzolban** jelenik meg.

## Program leállítása

- A programok maguktól véget érnek, amikor elérik az utolsó sort (az **ismételd örökké** blokkot tartalmazó blokkprogram addig fut, amíg le nem állítod).
- A kódod bármely pontjáról leállíthatod a `hub.exit()` hívással.
- A hub **középső gombját 2 másodpercig nyomva tartva** bármelyik program leáll.

## Újratöltés

Az **Újratöltés** (a Futtatás mellett) leállítja a futó programot, feltölti a módosított fájlokat, és újra elindítja. Ha szerkesztés közben ezt automatikusan szeretnéd, nyisd meg a **Beállítások → Futtatás és újratöltés** részt: a blokkfájloknak, a jelenetfájloknak és a Python-fájloknak külön szabályuk van — ki, késleltetés után az utolsó módosításodtól számítva, vagy amikor elhagyod a szerkesztőt (kívülre kattintasz, fájlfület vagy ablakot váltasz).

## Több hub

Az **Eszközök** fülön egyszerre több hubot is csatlakoztathatsz. Kattints egy hubra, hogy ő legyen az *aktív*: a **Futtatás**, a **Feltöltés** és a konzol bevitele őt használja. Az egyes sorokban lévő ▶ / ■ gombok az adott hubon futtatják vagy állítják le a megnyitott projektet, a jobb kattintás pedig továbbiakat kínál (a hub átnevezése, firmware-frissítés, lecsatlakozás).

Ha különböző hubokon különböző fájlokat akarsz futtatni, adj a projektnek **szerepeket**: nyisd meg a **Futtatás ▾ → Szerepek és eszköz…** ablakot, adj hozzá minden hubhoz egy szerepet (például a *Robot 1* a `robot1.py`-t futtatja, a *Robot 2* a `robot2.py`-t), és válaszd ki, melyik hub játssza. A **Futtatás** ezután egyszerre indítja az összes szerepet; minden hub megkapja az összes projektfájlt, így közös modulokat is használhatnak. A szerepek a projekttel együtt mentődnek; hogy melyik hub melyik szerepet játssza, azt ez a böngésző jegyzi meg, így egy másik számítógépen csak újra ki kell választanod a hubokat.

A hubok a nevükkel jelennek meg. Ha átnevezel egy hubot (jobb kattintás → *Átnevezés…*), az új név magán a hubon tárolódik, így minden számítógépen így látszik.

## Hubok és panelek

A B2OP Hub mellett a szerkesztő bármelyik ESP32-S3 panellel működik, amelyen a *Generic ESP32-S3* firmware fut (nincsenek motorportjai, képernyője vagy gombjai, csak a lábai). A blokk-eszköztár csak azokat a blokkokat mutatja, amelyeket a projekt eszköze futtatni tud: hogy ez melyik eszköz, azt a blokkszerkesztő bal alsó sarkában lévő címke mutatja. Kattints rá (vagy a **Futtatás ▾ → Szerepek és eszköz…** menüre) a projekt eszközének kiválasztásához; egy szerep a saját fájljához más eszközt is használhat. Ha nem választasz, a szerkesztő a csatlakoztatott eszköz típusát követi, vagy a B2OP Hubot, ha nincs csatlakoztatott eszköz. Azok a blokkok, amelyeket az eszköz nem tud futtatni, a programodban maradnak, de figyelmeztető jelet kapnak.

A szabad lábakkal rendelkező eszközök (mint a Generic ESP32-S3) kapnak egy **Lábak** menüt: egy lábat magasra vagy alacsonyra kapcsolhatsz, beolvashatod (felhúzó vagy lehúzó ellenállással), analóg feszültséget mérhetsz rajta, vagy PWM-mel hajthatod meg (LED tompítása, hangjelző sípolása). A lábválasztó csak az eszköz használható lábait sorolja fel; a *boot láb* jelölésű lábakat az eszköz induláskor beolvassa, ezért akkor ne tartsd őket magasan vagy alacsonyan. A láb helyére számot vagy változót is illeszthetsz.

## Merre tovább?

- A **Példák** fülön kész programokat találsz, amelyeket megnyithatsz és módosíthatsz.
- [Hogyan futnak a programok](doc:guide:program-lifecycle): ciklusok, fájlok és mappák, és mit csinál a hub bekapcsoláskor.
- Minden függvény megtalálható ennek a Súgó fülnek a **Referencia** részében.
