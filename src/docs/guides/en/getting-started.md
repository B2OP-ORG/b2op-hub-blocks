# Getting started

Your hub runs **Python** programs. You write a program here in the editor, send it to the hub, and the hub does what the program says — spin motors, read sensors, light up, make sounds.

## Your first program

```python
import hub
import time

hub.led.setColor(0, 255, 0)   # green light
time.sleep(1)                 # wait one second
hub.led.setColor(255, 0, 0)   # red light
```

Connect your hub (**Devices** → **Connect**), then press **Run** at the top right of the editor. The light turns green, then red, and the program ends.

![The program in the editor, with the console below it](picture:app/run)

Prefer blocks? A new blocks file has a **when program starts** block (runs once) and a **repeat forever** block (runs again and again after it). Snap blocks into them and press **Run** the same way.

![The same program in blocks: green light, wait one second, red light](picture:blocks/first-program)

## Two modules do (almost) everything

- **`hub`** — everything built into the hub: [ports](doc:guide:ports), [light](doc:guide:light), [buttons](doc:guide:buttons), [motion sensor](doc:guide:motion-sensor), [screen](doc:guide:screen), [sound](doc:guide:sound) and [battery](doc:guide:battery).
- **`lpf2`** — the LEGO side: [motors](doc:guide:motors), [sensors](doc:guide:sensors), [colors](doc:guide:colors-and-constants) and even [other LEGO hubs](doc:guide:remote-control).

## Check what's plugged in

Plug a LEGO motor or sensor into port A and run:

```python
import hub, time

port = hub.ports.A
while True:
    if port.isDeviceConnected():
        print("I see:", port.device().name())
    time.sleep_ms(500)
```

The output appears in the **Console** at the bottom of the editor.

## Stopping a program

- Programs end by themselves when they reach the last line (a blocks program with **repeat forever** keeps going until you stop it).
- Call `hub.exit()` to stop from anywhere in your code.
- Hold the hub's **center button for 2 seconds** to stop any program.

## Reloading

**Reload** (next to Run) stops the running program, uploads the files you changed and runs it again. To do that automatically while you edit, open **Settings → Run & reload**: blocks files, scene files and Python files each have their own rule — off, after a delay since your last change, or when you leave the editor (click outside it, switch file tab or switch window).

## Several hubs

You can connect more than one hub at a time under **Devices**. Click a hub to make it the *active* one: **Run**, **Upload** and the console's input use it. The ▶ / ■ buttons on each row run or stop the open project on that hub, and right-click gives more (rename the hub, update its firmware, disconnect).

To run different files on different hubs, pick a file for each hub: under **Devices**, every connected hub shows the file it runs (`main.py · not bound` at first). Click it and choose a file, for example `robot1.py` for one hub and `robot2.py` for the other (or right-click a file in the Explorer → **Hub that runs this file…**). **Run** then starts every connected hub on its file at once; each hub gets all project files, so they can share modules. The choice is saved with the project and uploaded to the hubs, so a hub runs its file on its own too: at boot on a device without a screen, or when you pick the project in the hub's menu. **Hubs & device…** in the Explorer's menu lists every hub of the project. To make the hubs work together, let them send each other messages (see [Messages between hubs](doc:guide:messages)).

Hubs are listed by their name. Rename a hub (right-click → *Rename…*) and the new name is stored on the hub itself, so it shows up that way on every computer.

## Hubs and boards

Besides the B2OP Hub, the editor works with any ESP32-S3 board running the *Generic ESP32-S3* firmware (no motor ports, screen or buttons; just its pins). The block toolbox only shows blocks the project's device can run: the chip in the bottom-left corner of the blocks editor shows which device that is. Click it (or **Hubs & device…** in the Explorer's menu) to choose the project's device; a file run by another kind of hub can use that device instead. Without a choice, the editor follows the connected device type, or the B2OP Hub when none is connected. Blocks the device can't run stay in your program but get a warning sign.

<a id="pins"></a>

Devices with free pins (like the Generic ESP32-S3) get a **Pins** menu: switch a pin high or low, read it (with a pull-up or pull-down resistor), measure an analog voltage, or drive it with PWM (dim an LED, beep a buzzer). The pin picker lists only the device's usable pins; pins marked *boot pin* are read when the device starts, so don't hold them high or low then. You can also plug a number or variable into the pin slot.

## Where next?

- Look at the **Examples** for ready-made programs you can open and change.
- [How programs run](doc:guide:program-lifecycle) explains loops, files and folders, and what the hub does when it turns on.
- Every function is listed under **Reference**, below the guides.
