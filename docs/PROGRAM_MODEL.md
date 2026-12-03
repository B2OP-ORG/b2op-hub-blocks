# Program Model — b2op-hub-blocks v2

This document describes how user programs are structured, executed on the hub, and generated from the block editor. It covers block categories, the Python execution model, the version header contract, and the Hub API reference.

---

## Block categories

The toolbox exposes eight block categories. Each maps to a set of block definitions (`src/blocks/defs/`) and a matching Python code generator (`src/blocks/generators/`).

| Category | File | Description |
| --- | --- | --- |
| `hub` | `hub.ts` | Core hub controls: LED color, buttons, IMU, power off, exit |
| `motor` | `motor.ts` | Encoder motor: start/stop by power or speed, rotate by degrees |
| `sensor` | `sensor.ts` | Port device access: detect device type, read sensor values |
| `neopixel` | `neopixel.ts` | NeoPixel LED strips, each a `NeoPixel`-typed Blockly variable, made on an LPF2 port pin (`hub.board`) or a free GPIO; dynamic category with "Create strip…" |
| `lvgl` | `lvgl.ts` | Basic LVGL UI widgets: screen, label, button, image |
| `raw` | `raw.ts` | Verbatim Python carriers made by Python → Blocks: `raw_python` (statements), `raw_python_expr` (one value), `python_import` (one import, hoisted to the top) |
| `scene` | `scene.ts` | Scenes: show / hide scenes, change their widgets, `when … is used` event hat; dynamic category built from the project's scene files |
| `remote` | `remote.ts` | Remote controller: read controls (`remote.<name>`), set indicators (`remote.send`); dynamic category built from the project's `.remote` layout |
| `advanced_hub` | `advanced_hub.ts` | IMU vectors, accel/gyro, board pins, logging |
| `advanced_motor` | `advanced_motor.ts` | Advanced motor control, encoder readback |

Advanced categories (`advanced_hub`, `advanced_motor`) are hidden by default. Enabling `settings.showAdvanced` reveals them without any code change — blocks are pre-tagged `advanced: true` and `toolbox.ts` filters on that flag.

---

## How programs execute on the hub

`runner.py` on the hub receives a Python source file and calls `exec()` on it. There are no lifecycle decorators, no event loop managed by the IDE runtime, and no `@on("setup")` / `@on("loop")` hooks. The script runs top-to-bottom, exactly like a normal Python program.

```python
import hub, lpf2
from lpf2 import devices
import time

# Setup: one typed handle per (port, device kind) a block uses
motor_a = hub.ports.A.device(devices.encoder_motor)

# Main loop: use while True for continuous behavior
while True:
    motor_a.startPower(50)
    time.sleep(0.1)
```

### Device handles

Device blocks never stop the program when the wrong device (or none) is
plugged in. Each port + kind a block uses gets a typed handle from the
firmware, `hub.ports.X.device(devices.<class>)`, named `<kind>_<port>`
(`motor_a`, `basic_motor_b`, `color_sensor_c`, `distance_sensor_d`,
`color_distance_sensor_a`). The handle always exists: while no device of that
kind is on the port it does nothing (commands are ignored, readings return
`0`), and it starts working as soon as the right device is plugged in — even
after another one was there. Two kinds on one port get two handles. Needs
firmware with `port.device(cls)`; older firmware raises `TypeError` on the
argument. Handle names are reserved, so user variables never shadow them.

---

## when_program_starts hat

All blocks under the **"when program starts"** hat are emitted as top-level statements in the generated Python. There is no wrapper function. Statements are emitted in order.

Use `controls_whileUntil` (while True) inside the hat for continuous loops.

---

## Button callbacks

Button handler hats (`on button X pressed`) become `@hub.buttons.on()` decorated functions, emitted before the main body:

```python
@hub.buttons.on("center")
def _on_btn_center():
    hub.exit()
```

A function only gets `global` for the variables its blocks assign (all
variables are program-wide; Python needs the declaration only for
assignment), minus its remembered locals. The same goes for procedures. A hat
converted from Python keeps the source's function name when it is free.

The C firmware layer calls these automatically on rising edge — no polling needed.

---

## Python → Blocks

Switching a Python file to Blocks mode translates it (`codegen/pythonToBlocks/`).
The goal is to keep every line: whatever has no block stays verbatim.

- **Parsing.** A Python-subset parser (`parser.ts`, AST in `ast.ts`) never
  fails as a whole: a statement it can't read (class, try, with, …) becomes a
  `raw_python` block covering its lines; an expression it doesn't model
  (lambda, comprehension, f-string, tuple, …) becomes a `raw_python_expr`
  block inside the block that uses it, so the surrounding statement still
  translates. Comments become block comments (or stay in the raw block).
- **Templates.** Patterns come from the generators themselves
  (`templates.ts`): every block type is generated once per dropdown
  combination with placeholder blocks in its inputs and sentinel values in
  its text / number / variable fields (plus a number-literal variant where a
  generator folds an offset into literals, e.g. 1-based list indexes). The
  translator matches the AST against them structurally (`match.ts`), so
  parentheses and spacing don't matter, and new blocks translate without a
  hand-written matcher. Among several matches it takes the one leaving the
  least code raw, then one whose inputs fit their types, then one the
  generator writes back exactly, then toolbox blocks.
- **Built by hand.** Literals, variables, `if/elif/else`, `while`, `for`
  (`range` with literal bounds → `for … from … to`, `count` loops → `repeat`,
  anything else → `for each` over the iterable), procedures (`def` with an
  optional final `return`), button hats, scene event hats and the final
  `while True:` of a `repeat forever` hat.
- **Imports and generated definitions.** Imports, device handles, helper
  functions, `_scr = …` and Blockly's `x = None` declarations are left out,
  then the blocks are generated once: whatever that output lacks is put back
  (imports as `python_import` blocks, the rest as raw). Import aliases
  (`import time as t`, `from time import sleep`, `from lpf2 import color`)
  match blocks under their full names; an alias import is dropped once the
  blocks import the module themselves and no raw code uses the alias.
- **Device handles.** `x = hub.ports.A.device(devices.encoder_motor)` aliases
  (and the older `dev_a = hub.ports.A.device()` + `isinstance` / `raise
  TypeError` guard) translate to the typed handle; the original lines stay
  only if raw code still uses the alias.
- **Functions and scope.** Button / scene handlers and procedures keep their
  source function name and local variables in the hat / procedure block's
  `data` (JSON `{ "name": …, "locals": [...] }`). Locals are ordinary
  workspace variables, but the generator never declares them `global` in that
  function, so they stay local exactly as in the source (handlers run in
  their own threads). A source `global` for a name only raw code assigns is
  kept as a raw line. `x += v` is kept as `x += v` (`set` block marked
  `data: "aug"`).
- **Check.** The mode switch regenerates Python from the new blocks and
  compares structure (`samePython` / `sameProgram` in `codegen/translate.ts`):
  parentheses, quoting, import order, extra generator boilerplate, extra
  variable declarations, where top-level functions sit and `global`s for
  names a function never assigns don't count; comments and the source's own
  declarations do.

The version tag older editors wrote (`# b2op-hub-blocks v2.0.0`) is ignored.

---

## Hub API reference

| Task | Python |
| --- | --- |
| Sleep | `time.sleep(seconds)` |
| Exit program | `hub.exit()` |
| LED color (named) | `hub.led.setColorIdx(lpf2.color.RED)` |
| LED color (RGB) | `hub.led.setColor(r, g, b)` |
| Button pressed? | `hub.buttons.center()` → bool |
| IMU pitch/yaw/roll | `hub.imu.pitch`, `hub.imu.yaw`, `hub.imu.roll` |
| Reset IMU | `hub.imu.reset()` |
| Power off | `hub.powerOff()` |

Full type stubs for `hub`, `lpf2`, `lvgl`, and MicroPython stdlib live in `src/lsp/stubs/files/`. Refresh them with `npm run sync-stubs -- --src ../Lpf2-micropython` after any firmware stub change.

---

## Project file format

Project files use format `"b2op-hub-blocks"` and semantic version `"2.0.0"`. Old files with format `"b2op-hub-blocks"` are accepted by `parseProject()` but marked as stale — the UI shows a warning.

Settings fields added in v2 (`lspMode`, `lspRemoteUrl`, `showAdvanced`) are merged from `DEFAULT_SETTINGS` into older saves on load, so old projects open without errors.
