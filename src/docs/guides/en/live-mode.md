# Live mode

Normally **Run** uploads your program to the hub and the hub runs it. In **live mode** the program runs right here in the editor, in your browser, and the hub only does what the program tells it: start a motor, set the light, play a sound. The hub's buttons, motion sensor, battery and ports report back to the program all the time.

Turn it on with the **Live** button next to **Run**. It is saved with the project.

## Why use it

- **Nothing is uploaded**: change a line and press **Run** again.
- **Your program keeps working the same**: `import hub`, `hub.ports.A`, `hub.buttons`, `time.sleep_ms` and the other hub functions are all there.
- The [remote controller](doc:guide:app-controls) talks to the program directly.

## What you need

- **Chrome or Edge 137 or newer** (live mode uses a newer browser feature). Other browsers show a message.
- Hub firmware that knows live mode (hub protocol 1.7 or newer). Older hubs show a message too — update the firmware or turn live mode off.
- Internet the first time: the editor downloads Python (about 10 MB) and keeps it afterwards.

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

## What doesn't work in live mode

- **Scenes and the `lvgl` screen library** — the screen is drawn by the hub. Turn live mode off for programs with scenes.
- Pin interrupts (`Pin.irq`) and `machine.Timer` callbacks: use a loop with `time.sleep_ms` instead.
- `lpf2.virtual` (pretend devices), port expanders, `network`, `espnow` and `bluetooth`.

Using one of these shows a clear error in the console. Turn live mode off to run that program on the hub.
