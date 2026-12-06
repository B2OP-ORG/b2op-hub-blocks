# Hang

A hangszóróval rendelkező hubok sípolni, hangjegyeket és dallamokat játszani, valamint zenét és hangfájlokat lejátszani is tudnak. Ehhez a `hub.audio` kell.

## Sípolás

::: api hub.audio.beep

```python
import hub
hub.audio.beep(440, 500)     # egy A hang fél másodpercig
```

## Hangjegyek és dallamok

::: api hub.audio.note

```python
hub.audio.set_note_speed(120)
hub.audio.note("C4", 1)
hub.audio.note("E4", 1)
hub.audio.note("G4", 2)
```

Egy egész dallamot is lejátszhatsz `(hangjegy, ütés)` párok listájából:

```python
hub.audio.play_melody_from_list([
    ("C4", 1), ("E4", 1), ("G4", 1), ("C5", 2),
    ("G4", 1), ("C5", 3),
])
```

Vagy valamelyik beépített dallamot:

::: api hub.audio.play_melody

## Milyen a hangja

::: api hub.audio.set_wave_type

## Zene- és hangfájlok

Tedd a fájlokat az SD-kártyára, és játszd le őket:

```python
hub.audio.play_midi("/sd/song.mid")
hub.audio.play("/sd/sound.wav")
```

## Fuss tovább lejátszás közben

Add meg a `block=False` paramétert, és a programod tovább fut, amíg a hang szól:

```python
import time

hub.audio.play_midi("/sd/song.mid", block=False)
while not hub.audio.is_finished():
    hub.led.setColor(0, 0, 255)
    time.sleep_ms(100)
```

A `hub.audio.stop()` minden hangot leállít.
