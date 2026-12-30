# Screen

The hub has a small color screen (160 × 128 pixels).

## Brightness

```python
import hub

hub.lcd.on()             # full brightness
hub.lcd.backlight(64)    # dimmer (0..255)
hub.lcd.off()            # dark
```

::: api hub.lcd.backlight

For whole screen layouts, the scene editor is easier: see [Scenes](doc:guide:scenes).

## Drawing with LVGL

To show text, buttons and pictures, use the `lvgl` module. It's ready, with an empty screen, as soon as your program starts.

**Updating the screen is your program's job.** Nothing redraws it in the background: whatever you change only appears when your program calls `lv.timer_handler()`, and that call is also what makes scene buttons react. Call it again and again, in your loop:

```python
import lvgl as lv, time

label = lv.label(lv.screen_active())
label.set_text("Hello!")
label.center()

while True:
    lv.timer_handler()
    time.sleep_ms(5)
```

![The hub's screen with Hello! in the middle](picture:screens/hello)

If your program stops calling it — a long `time.sleep`, a loop without it, or the program has ended — the screen freezes on its last picture.

The *Lcd* example under **Examples** shows more.

### In blocks

- Once your program uses the screen (a *Screen* or *Scenes* block), every loop — and **repeat forever** — updates the screen at the end of each round.
- **update screen** updates it right away, for example in the middle of a long round.
- **don't update screen in this loop** turns the automatic update off for the loop it sits in (loops inside it still update). Use it when you want to decide yourself when the screen changes, with **update screen**.
- A program with no loop never updates the screen after the first picture: add a **repeat forever**.

## Videos

Play `.avi` video clips from the SD card with `hub.video` — see [Video](doc:api:hub.video).

```python
hub.video.play("/sd/clip.avi")
```
