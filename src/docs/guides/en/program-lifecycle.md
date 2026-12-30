# How programs run

## Nothing runs on its own

When the hub turns on, it shows its menu and waits. It runs a program only when you press **Run** in the editor or pick one in the hub's **Run program** menu. Files called `main.py` or `boot.py` are *not* started when the hub turns on — `main.py` only marks where a project starts (see *Projects with several files* below).

Devices without a screen (such as a generic ESP32-S3 board) have no menu, so they start a program by themselves when they turn on: the file this device runs in the project you last uploaded or ran from the editor.

## Start to finish

The hub runs your program from top to bottom, just like any Python script. When it reaches the end, it shows **Done**.

A program that should keep going — a robot that drives around, a sensor that keeps watching — needs a loop:

```python
import hub, time

while True:
    print(hub.imu.pitch)
    time.sleep_ms(10)
```

> **Tip:** Always put a short pause such as `time.sleep_ms(10)` inside a `while True` loop. The hub uses those pauses to handle button presses and to let you stop the program.

## In blocks

A new blocks file starts with two blocks:

- **when program starts** — runs once, first. Put setup here: show a scene, reset the motion sensor, set starting values.
- **repeat forever** — runs again and again after that, until the program is stopped.

![When program starts and repeat forever, each with blocks inside](picture:blocks/start-forever)

You don't have to use both: a program with only **when program starts** ends when its last block is done. In Python, **repeat forever** becomes a `while True:` loop at the end of the program. The editor adds a 10 ms pause at the end of each round for you — unless the last block in it is already a **wait** block.

## The screen is yours

While your program runs, nothing updates the screen for you. Changes only show up — and scene buttons only work — when your program calls `lv.timer_handler()`. In blocks, loops and **repeat forever** do that at the end of every round once your program uses the screen. See [Screen](doc:guide:screen).

## Stopping

- Reach the end of the program, or call:

::: api hub.exit

- Hold the **center button for 2 seconds** — this always stops the program.
- If your program crashes, the hub shows **Error** and the console tells you what went wrong.

## Turning the hub off

Hold the **center button for 5 seconds**, or from code:

::: api hub.powerOff

## Projects with several files

A project can have more than one file. `main.py` is where it starts, and it can `import` the other files next to it:

```text
robot/
├── main.py      # import drive
└── drive.py
```

When you upload a project, it goes into its own folder on the hub's SD card. On the hub, the **Run program** menu shows project folders with a ▶ icon: press center to run the project, or right to open the folder.

When the project's hubs run different files (picked under **Devices** in the editor), each hub knows which file is its own: pressing center in the menu runs that hub's file, and a hub that isn't in the project runs `main.py`.

## Doing things in the background

Some things happen without you having to check:

- Ports and sensors update themselves all the time — just read the values.
- Button functions registered with `hub.buttons.on(...)` run automatically, each in its own thread, when the button is pressed. Stop the ones still running with `hub.stop_callbacks()`; they're also stopped when the program ends (see [Buttons](doc:guide:buttons)).
- Sounds and videos can play while your code continues (`block=False`).
