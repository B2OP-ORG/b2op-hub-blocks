# Élő mód

A **Futtatás** általában feltölti a programot a hubra, és a hub futtatja. **Élő módban** a program itt, a szerkesztőben fut — a böngésződben, vagy az asztali alkalmazásban a gépeden —, a hub pedig csak azt teszi, amit a program mond neki: elindít egy motort, beállítja a fényt, lejátszik egy hangot. A hub gombjai, mozgásérzékelője, akkumulátora és portjai közben folyamatosan jelentenek a programnak.

Az **Élő** gombbal kapcsolhatod be a **Futtatás** mellett. A projekttel együtt mentődik.

## Mire jó

- **Semmi sem kerül feltöltésre**: módosíts egy sort, és nyomd meg újra a **Futtatás** gombot.
- **A program ugyanúgy működik**: az `import hub`, a `hub.ports.A`, a `hub.buttons`, a `time.sleep_ms` és a hub többi függvénye mind megvan.
- A [távirányító](doc:guide:app-controls) közvetlenül a programmal beszél.

## Mi kell hozzá

- Olyan hub-firmware, amely ismeri az élő módot (1.7-es vagy újabb hubprotokoll). Régebbi hubok esetén üzenet jelenik meg — frissítsd a firmware-t, vagy kapcsold ki az élő módot.
- **A böngészőben:** Chrome vagy Edge 137 vagy újabb (az élő mód egy újabb böngészőfunkciót használ; más böngészők üzenetet jelenítenek meg), és az első alkalommal internet: a szerkesztő letölti a Pythont (kb. 10 MB), és utána megtartja.
- **Az asztali alkalmazásban:** Python 3.10 vagy újabb a gépeden. Linuxon általában már megvan (`python3` csomag); Windowson telepítsd a python.org oldalról, és jelöld be az *Add python.exe to PATH* lehetőséget. Ha az alkalmazás nem találja, szól; az elérési útját a **Beállításokban** is megadhatod.

## Hogyan fut

- Futás közben a hub a **Live** feliratot és a fájl nevét mutatja, mintha a saját programja lenne.
- A **Leállítás**, az **Újratöltés** és a hub **középső gombjának 2 másodperces nyomva tartása** ugyanúgy leállítja, mint egy szokásos programot. Amikor a program véget ér, a motorok megállnak, és a hub a **Done** feliratot mutatja — vagy az **Error** feliratot, ha a program hibával leállt.
- A `print` kimenete és a hibaüzenetek a szokásos módon a konzolon jelennek meg.
- Ha több hub van a projekt fájljaihoz rendelve, a **Futtatás** hubonként egy programot indít, és mindegyik a saját hubját vezérli.

## Különbségek, amikre figyelj

- **Minden parancs eljut a hubig.** USB-n ez gyors; Bluetooth-on egy parancs akár néhány századmásodpercig is tarthat. Az a ciklus, amely másodpercenként több száz motorparancsot küld, élő módban lassabb. A mért értékek (gombok, szögek, portok, akkumulátor) nem utaznak: mindig rendelkezésre állnak.
- A **gomb- és üzenetkezelők** (`hub.buttons.on`, `hub.net.on`) működnek, és a program többi részével párhuzamosan futnak, mint a hubon.
- A `hub.net` üzenetek működnek. Ehhez a projekt leíró fájlja felkerül a hubra (így tudja, melyik projekthez tartozik); maga a program nem.
- A `machine` lábai, a PWM, az I2C és a többi működik, az objektumok a hubon maradnak. A `NeoPixel` LED-szalagok a szokásos sebességgel működnek.

## Az asztali alkalmazásban

- **A program a te összes jogoddal fut ezen a gépen.** A böngészővel ellentétben semmi sem zárja el: olvashatja, módosíthatja vagy törölheti a fájljaidat. Ezért mielőtt egy nem ezen a gépen készült projekt (megnyitott mappa, importált .zip, hubról letöltött projekt, példa) először élőben futna, az alkalmazás rákérdez. Csak akkor futtasd, ha megbízol a forrásában. Az **Új projekt** paranccsal készült projekteknél nincs kérdés.
- Az `input()` működik: a választ a konzol beviteli sorába írd.
- Egy hibaüzenetben a `File "main.py", line 4` részre kattintva megnyílik az a sor.
- A gépen a Python közönséges Python, nem a hub MicroPythonja: az egész számoknak nincs méretkorlátja, sokkal több a memória, és a gép moduljai (`os`, `json`, `random`, …) úgy viselkednek, mint egy számítógépen. Az a program, amely a hub korlátaira épít, másképp viselkedhet, mint a hubon.
- Amíg az élő mód be van kapcsolva, az alkalmazás minden hubhoz készenlétben tart egy Pythont, így a **Futtatás** azonnal indul.

## Ami élő módban nem működik

- **A jelenetek és az `lvgl` képernyőkönyvtár** — a képernyőt a hub rajzolja. Jeleneteket használó programoknál kapcsold ki az élő módot.
- Lábmegszakítások (`Pin.irq`) és `machine.Timer` visszahívások: használj helyettük `time.sleep_ms`-et tartalmazó ciklust.
- Más LEGO-hubok és távirányítók (`lpf2.simple_hub`, `lpf2.hub`), a [LEGO-hub utánzása](doc:guide:pretend-to-be-a-hub) és az `lpf2.power_functions`.
- Az `lpf2.virtual` (kitalált eszközök), a portbővítők, a `network`, az `espnow` és a `bluetooth`.

Ezek használatakor a konzolon érthető hibaüzenet jelenik meg. Kapcsold ki az élő módot, és a program a hubon fut.
