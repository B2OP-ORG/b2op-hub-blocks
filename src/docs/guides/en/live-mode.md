# Live mode

Normally **Run** uploads your program to the hub and the hub runs it. In **live mode** the program runs right here in the editor — in your browser, or in the desktop app on your computer — and the hub only does what the program tells it: start a motor, set the light, play a sound. The hub's buttons, motion sensor, battery and ports report back to the program all the time.

Turn it on with the **Live** button next to **Run**. It is saved with the project.

## Why use it

- **Nothing is uploaded**: change a line and press **Run** again.
- **Your program keeps working the same**: `import hub`, `hub.ports.A`, `hub.buttons`, `time.sleep_ms` and the other hub functions are all there.
- The [remote controller](doc:guide:app-controls) talks to the program directly.

## What you need

- Hub firmware that knows live mode (hub protocol 1.7 or newer). Older hubs show a message — update the firmware or turn live mode off.
- **In the browser:** Chrome or Edge 137 or newer (live mode uses a newer browser feature; other browsers show a message), and internet the first time: the editor downloads Python (about 10 MB) and keeps it afterwards.
- **In the desktop app:** Python 3.10 or newer on your computer. On Linux it is usually there already (package `python3`); on Windows, install it from python.org and tick *Add python.exe to PATH*. If the app doesn't find it, it says so; you can also set its path in **Settings**.

## How it runs

- The hub shows **Live** and the file name while the program runs, like a program of its own.
- **Stop**, **Reload** and holding the hub's **center button for 2 seconds** stop it, just like a normal program. When the program ends, motors stop and the hub shows **Done** — or **Error** if the program crashed.
- `print` and error messages appear in the console as usual.
- With several hubs bound to files of the project, **Run** starts one program per hub, each driving its own hub.

## Differences to keep in mind

- **Every command travels to the hub.** Over USB that is quick; over Bluetooth each command can take a few hundredths of a second. A loop that sends hundreds of motor commands per second is slower in live mode. Readings (buttons, angles, ports, battery) don't travel: they are always there.
- **Button and message callbacks** (`hub.buttons.on`, `hub.net.on`) work, and run alongside the rest of the program as on the hub.
- `hub.net` messages work. The project's description file is uploaded to the hub for that (so it knows which project it belongs to); the program itself is not.
- `machine` pins, PWM, I2C and so on work, with the objects kept on the hub. `NeoPixel` strips work at the normal speed.

## In the desktop app

- **The program runs with all your rights on this computer.** Unlike in the browser, nothing keeps it in: it could read, change or delete your files. So before a project that was not made on this computer (an opened folder, an imported .zip, a project from a hub, an example) runs live for the first time, the app asks. Run it only if you trust where it came from. Projects you make with **New project** don't ask.
- `input()` works: type the answer into the console's input line.
- A click on `File "main.py", line 4` in an error message opens that line.
- Python on the computer is ordinary Python, not the hub's MicroPython: whole numbers have no size limit, there is far more memory, and modules of the computer (`os`, `json`, `random`, …) behave as on a computer. A program that relies on the hub's limits may act differently than on the hub.
- While live mode is on, the app keeps a Python ready for each hub, so **Run** starts at once.

## What doesn't work in live mode

- **Scenes and the `lvgl` screen library** — the screen is drawn by the hub. Turn live mode off for programs with scenes.
- Pin interrupts (`Pin.irq`) and `machine.Timer` callbacks: use a loop with `time.sleep_ms` instead.
- Other LEGO hubs and remotes (`lpf2.simple_hub`, `lpf2.hub`), [pretending to be a LEGO hub](doc:guide:pretend-to-be-a-hub) and `lpf2.power_functions`.
- `lpf2.virtual` (pretend devices), port expanders, `network`, `espnow` and `bluetooth`.

Using one of these shows a clear error in the console. Turn live mode off to run that program on the hub.
