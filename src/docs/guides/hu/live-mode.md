# Élő mód

A **Futtatás** általában feltölti a programot a hubra, és a hub futtatja. **Élő módban** a program itt, a szerkesztőben, a böngésződben fut, a hub pedig csak azt teszi, amit a program mond neki: elindít egy motort, beállítja a fényt, lejátszik egy hangot. A hub gombjai, mozgásérzékelője, akkumulátora és portjai közben folyamatosan jelentenek a programnak.

Az **Élő** gombbal kapcsolhatod be a **Futtatás** mellett. A projekttel együtt mentődik.

## Mire jó

- **Semmi sem kerül feltöltésre**: módosíts egy sort, és nyomd meg újra a **Futtatás** gombot.
- **A program ugyanúgy működik**: az `import hub`, a `hub.ports.A`, a `hub.buttons`, a `time.sleep_ms` és a hub többi függvénye mind megvan.
- A [távirányító](doc:guide:app-controls) közvetlenül a programmal beszél.

## Mi kell hozzá

- **Chrome vagy Edge 137 vagy újabb** (az élő mód egy újabb böngészőfunkciót használ). Más böngészők üzenetet jelenítenek meg.
- Olyan hub-firmware, amely ismeri az élő módot (1.7-es vagy újabb hubprotokoll). Régebbi hubok esetén is üzenet jelenik meg — frissítsd a firmware-t, vagy kapcsold ki az élő módot.
- Az első alkalommal internet: a szerkesztő letölti a Pythont (kb. 10 MB), és utána megtartja.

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

## Ami élő módban nem működik

- **A jelenetek és az `lvgl` képernyőkönyvtár** — a képernyőt a hub rajzolja. Jeleneteket használó programoknál kapcsold ki az élő módot.
- Lábmegszakítások (`Pin.irq`) és `machine.Timer` visszahívások: használj helyettük `time.sleep_ms`-et tartalmazó ciklust.
- Az `lpf2.virtual` (kitalált eszközök), a portbővítők, a `network`, az `espnow` és a `bluetooth`.

Ezek használatakor a konzolon érthető hibaüzenet jelenik meg. Kapcsold ki az élő módot, és a program a hubon fut.
