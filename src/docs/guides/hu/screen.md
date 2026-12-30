# Képernyő

A hubon van egy kis színes képernyő (160 × 128 pixel).

## Fényerő

```python
import hub

hub.lcd.on()             # teljes fényerő
hub.lcd.backlight(64)    # halványabb (0..255)
hub.lcd.off()            # sötét
```

::: api hub.lcd.backlight

Teljes képernyőelrendezésekhez a jelenetszerkesztő egyszerűbb: lásd: [Jelenetek](doc:guide:scenes).

## Rajzolás LVGL-lel

Szöveg, gombok és képek megjelenítéséhez az `lvgl` modult használd. Amint a programod elindul, készen áll, egy üres képernyővel.

**A képernyő frissítése a programod dolga.** A háttérben semmi sem rajzolja újra: bármit módosítasz, csak akkor jelenik meg, amikor a programod meghívja az `lv.timer_handler()` függvényt, és ez a hívás az is, amitől a jelenet gombjai reagálnak. Hívd újra és újra a ciklusodban:

```python
import lvgl as lv, time

label = lv.label(lv.screen_active())
label.set_text("Hello!")
label.center()

while True:
    lv.timer_handler()
    time.sleep_ms(5)
```

![A hub képernyője, középen a Hello! felirattal](picture:screens/hello)

Ha a programod abbahagyja a hívását — egy hosszú `time.sleep`, egy ciklus nélküle, vagy a program véget ért —, a képernyő megfagy az utolsó képén.

> **Megjegyzés:** a hub beépített betűtípusaiban nincsenek ékezetes betűk, ezért a képernyőre írt szövegekben ékezet nélkül írj (`"Szia!"`, `"Kesz"`).

A *Lcd* példa (a **Példák** között) többet is mutat.

### Blokkokkal

- Amint a programod használja a képernyőt (egy *Képernyő* vagy *Jelenetek* blokk), minden ciklus — és az **ismételd örökké** — minden kör végén frissíti a képernyőt.
- A **frissítsd a képernyőt** azonnal frissíti, például egy hosszú kör közepén.
- A **ne frissítsd a képernyőt ebben a ciklusban** kikapcsolja az automatikus frissítést abban a ciklusban, amelyben van (a benne lévő ciklusok továbbra is frissítenek). Akkor használd, ha magad akarod eldönteni a **frissítsd a képernyőt** blokkal, mikor változzon a képernyő.
- Ciklus nélküli program az első kép után soha nem frissíti a képernyőt: adj hozzá egy **ismételd örökké** blokkot.

## Videók

Az SD-kártyán lévő `.avi` videoklipeket a `hub.video` játssza le — lásd: [Videó](doc:api:hub.video).

```python
hub.video.play("/sd/clip.avi")
```
