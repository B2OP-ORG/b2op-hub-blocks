// Block texts: blocks.<type>.message is the block's text with %1, %2, … where its
// inputs / fields go (keep every %N; their order may change), .tooltip its hover help.
// options.<FIELD>.<value> labels dropdown entries (a block's own `options` win).
// Python names, code and values stay unchanged.
export const blocks = {
  when_program_starts: {
    message: "when program starts %1 %2",
    tooltip: "Runs once when the program starts, before 'repeat forever'. Put setup here: show a scene, reset the motion sensor, set starting values.",
  },
  program_forever: {
    message: "repeat forever %1 %2",
    tooltip: "Runs again and again after 'when program starts' has finished, until the program is stopped. A short pause (10 ms) is added after each round unless the last block is a 'wait'.",
  },
  hub_wait: {
    message: "wait %1 seconds",
    tooltip: "Sleep for SECONDS (calls time.sleep).",
  },
  hub_quit: {
    message: "quit program",
    tooltip: "Exit the program. Runner shows Done screen.",
  },
  hub_led_color: {
    message: "set hub LED to %1",
    tooltip: "Set the hub's built-in LED to a color (color index, e.g. from a 'color' block or a color sensor).",
  },
  hub_led_rgb: {
    message: "set hub LED red %1 green %2 blue %3",
  },
  hub_button_pressed: {
    message: "button %1 pressed?",
  },
  on_button_pressed: {
    message: "on button %1 pressed %2 %3",
    tooltip: "Hat. Body runs in its own thread on each press of the selected button (pressing again while it runs starts another copy). Registered via `hub.buttons.on(name)`.",
  },
  hub_stop_callbacks: {
    message: "stop all button and message scripts",
    tooltip: "Stop every 'on button pressed' and 'when I receive message' script that is still running (hub.stop_callbacks()). From inside such a script it stops the others. They run again on the next press / message.",
  },
  hub_imu_axis: {
    message: "IMU %1",
  },
  hub_imu_reset: {
    message: "reset IMU",
  },
  hub_poweroff: {
    message: "power off hub",
  },
  color_literal: {
    message: "color %1",
  },
  motor_start_speed: {
    message: "motor %1 start at speed %2",
  },
  motor_start_power: {
    message: "motor %1 start at power %2",
  },
  motor_stop: {
    message: "motor %1 stop",
  },
  motor_run_for_time: {
    message: "motor %1 run for %2 ms at speed %3",
  },
  motor_run_for_degrees: {
    message: "motor %1 run %2 degrees at speed %3",
  },
  motor_goto_position: {
    message: "motor %1 go to position %2 at speed %3",
  },
  motor_reset_encoder: {
    message: "motor %1 reset encoder",
  },
  color_get_color: {
    message: "color at %1",
  },
  color_get_reflectivity: {
    message: "reflectivity at %1",
  },
  color_get_rgb: {
    message: "RGB at %1",
  },
  color_set_light: {
    message: "color sensor %1 light L1 %2 L2 %3 L3 %4",
  },
  distance_get: {
    message: "distance at %1",
  },
  distance_set_light: {
    message: "distance sensor %1 light L1 %2 L2 %3 L3 %4 L4 %5",
  },
  color_distance_get_color: {
    message: "color+distance color at %1",
  },
  color_distance_get_distance: {
    message: "color+distance distance at %1",
  },
  hub_imu_accel: {
    message: "accel %1 (mG)",
  },
  hub_imu_gyro: {
    message: "gyro rate %1 (dps)",
  },
  hub_imu_calibrated: {
    message: "IMU calibrated?",
  },
  hub_log_level: {
    message: "set log level %1",
    options: {
      LEVEL: { "0": "error", "1": "warn", "2": "info", "3": "debug" },
    },
  },
  hub_lcd_backlight: {
    message: "LCD backlight %1",
  },
  hub_lcd_backlight_duty: {
    message: "LCD backlight duty %1",
  },
  port_disable: {
    message: "disable port %1",
    tooltip: "Disable the port's LPF2 driver so its pins can be repurposed (e.g. NeoPixel).",
  },
  port_enable: {
    message: "enable port %1",
    tooltip: "Re-enable the port's LPF2 driver after a previous disable().",
  },
  hub_lcd_fill: {
    message: "LCD fill RGB565 %1",
  },
  motor_set_acc_time: {
    message: "motor %1 acceleration time %2 ms profile %3",
  },
  motor_set_dec_time: {
    message: "motor %1 deceleration time %2 ms profile %3",
  },
  basic_motor_power: {
    message: "basic motor %1 power %2",
    tooltip: "For unencoded motors (train motor, plain DC). Power only.",
  },
  motor_get_position: {
    message: "motor %1 position",
  },
  motor_get_speed: {
    message: "motor %1 speed",
  },
  lvgl_screen_bg: {
    message: "set screen background %1",
    tooltip: "Hex color e.g. 0xFF0000 for red.",
  },
  lvgl_clear_screen: {
    message: "clear screen",
  },
  lvgl_label: {
    message: "show text %1 at x %2 y %3",
  },
  lvgl_rect: {
    message: "rectangle x %1 y %2 w %3 h %4 color %5",
  },
  lvgl_circle: {
    message: "circle x %1 y %2 diameter %3 color %4",
  },
  lvgl_line: {
    message: "line from x %1 y %2 to x %3 y %4 color %5 width %6",
  },
  lvgl_update_screen: {
    message: "update screen",
    tooltip: "Redraw the screen and handle button presses for scenes. The screen only changes when this runs. Loops (and 'repeat forever') already do it at the end of every round when the program uses the screen; use it to update the screen in the middle of a round.",
  },
  lvgl_no_screen_update: {
    message: "don't update screen in this loop",
    tooltip: "Put this directly inside a loop (or 'repeat forever') to stop it updating the screen at the end of every round. Loops inside it still update the screen. Use 'update screen' to update it yourself.",
  },
  lvgl_hex_color: {
    message: "color hex %1",
  },
  neopixel_init: {
    message: "set %1 to NeoPixels on port %2 pin %3 count %4",
    tooltip: "Disables the port and creates a NeoPixel strip on the chosen port pin. Place in setup.",
  },
  neopixel_init_pin: {
    message: "set %1 to NeoPixels on pin %2 count %3",
    tooltip: "Creates a NeoPixel strip whose data line is on a GPIO pin of the device. Place in setup.",
  },
  neopixel_set_rgb: {
    message: "set %1 pixel %2 to R %3 G %4 B %5",
    tooltip: "Set one pixel (0 = first). Shows after 'update'.",
  },
  neopixel_set_hsv: {
    message: "set %1 pixel %2 to hue %3 sat %4 val %5",
    tooltip: "Hue/saturation/value each 0.0-1.0. Hue wraps. Shows after 'update'.",
  },
  neopixel_fill: {
    message: "fill %1 with R %2 G %3 B %4",
    tooltip: "Set every pixel to one colour. Shows after 'update'.",
  },
  neopixel_clear: {
    message: "clear %1",
    tooltip: "Fill all pixels black and write.",
  },
  neopixel_rainbow: {
    message: "rainbow on %1 start hue %2 step %3 sat %4 val %5",
    tooltip: "Draw HSV rainbow across the strip and write. Values 0.0-1.0.",
  },
  neopixel_write: {
    message: "update %1",
    tooltip: "Push buffered pixel values to the strip.",
  },
  neopixel_length: {
    message: "pixel count of %1",
  },
  raw_python: {
    message: "raw Python code",
    tooltip: "Verbatim Python. Populated when converting a Python project to Blocks; edit the source in Python mode.",
  },
  raw_python_expr: {
    message: "%1",
    tooltip: "Verbatim Python value. Populated when converting a Python project to Blocks; edit the source in Python mode.",
  },
  python_import: {
    message: "%1",
    tooltip: "A Python import (e.g. `import math` or `from machine import Pin`). Goes to the top of the program.",
  },
  remote_get_number: {
    message: "remote %1",
    tooltip: "Current value of a number control in the remote controller.",
  },
  remote_get_bool: {
    message: "remote %1",
    tooltip: "Current value of an on/off control in the remote controller.",
  },
  remote_get_text: {
    message: "remote %1",
    tooltip: "Current value of a text control in the remote controller.",
  },
  remote_set_indicator: {
    message: "set remote %1 to %2",
    tooltip: "Show a value on an indicator in the remote controller, or set a control (it moves in the remote controller too).",
  },
  scene_show: {
    message: "show scene %1",
    tooltip: "Show the scene (everything else on the screen is hidden) and let the hub buttons use its widgets.",
  },
  scene_hide: {
    message: "hide scene %1",
    tooltip: "Hide the scene.",
  },
  scene_is_shown: {
    message: "scene %1 is shown",
    tooltip: "True while the scene is visible.",
  },
  scene_set_text: {
    message: "set text of %1 to %2",
    tooltip: "Change the text of a label, button, checkbox, text box or QR code.",
  },
  scene_set_value: {
    message: "set value of %1 to %2",
    tooltip: "Bar / arc / slider: the value. Roller / dropdown: the selected item (0 = first). Tabs: the active tab.",
  },
  scene_get_value: {
    message: "value of %1",
    tooltip: "Bar / arc / slider: the value. Menu list / roller / dropdown: the selected item (0 = first, -1 = none). Tabs: the active tab.",
  },
  scene_selected_text: {
    message: "selected text of %1",
    tooltip: "Text of the selected item of a menu list, roller, dropdown or the active tab.",
  },
  scene_set_items: {
    message: "set items of %1 to %2",
    tooltip: "Replace the options of a menu list, roller or dropdown with a list of texts.",
  },
  scene_set_checked: {
    message: "set %1 on %2",
    tooltip: "Tick / untick a checkbox, switch a switch, or turn an LED on / off.",
  },
  scene_is_checked: {
    message: "%1 is on",
    tooltip: "True when the checkbox is ticked / the switch is on.",
  },
  scene_set_color: {
    message: "set %1 of %2 to %3",
    tooltip: "Colour: text / indicator / line / LED colour (as in the scene editor). Background: the widget's background.",
  },
  scene_set_visible: {
    message: "%1 %2",
    tooltip: "Show or hide one widget of a scene.",
  },
  scene_move: {
    message: "move %1 to x %2 y %3",
    tooltip: "Move a widget (position inside its parent, in pixels).",
  },
  scene_focus: {
    message: "focus %1",
    tooltip: "Move the button focus to this widget (its scene must be shown).",
  },
  scene_chart_add: {
    message: "add %1 to chart %2",
    tooltip: "Add a value to the right of a chart (the oldest one scrolls out).",
  },
  scene_chart_points: {
    message: "set number of points of chart %1 to %2",
    tooltip: "How many points / bars the chart shows (at least 2).",
  },
  scene_on_event: {
    message: "when %1 is used %2 %3",
    tooltip: "Runs when the widget is used with the hub buttons: a button is pressed, a menu item / roller / dropdown option / tab is picked, a slider moves, a checkbox or switch changes. Needs a loop that keeps the screen updating.",
  },
  scene_event_index: {
    message: "picked item number",
    tooltip: "Inside \"when … is used\": the picked menu item / option / tab (0 = first).",
  },
  scene_event_text: {
    message: "picked item text",
    tooltip: "Inside \"when … is used\": text of the picked menu item / option / tab.",
  },
  scene_event_value: {
    message: "new value",
    tooltip: "Inside \"when … is used\": the slider value, or True / False for a checkbox or switch.",
  },
  net_send: {
    message: "send message %1 to %2",
    tooltip: "Send a message to the other hubs of this project (or to one hub). Their 'when I receive message' scripts run. hub.net.send(name)",
  },
  net_send_value: {
    message: "send message %1 with value %2 to %3",
    tooltip: "Send a message with a value (number, text or True / False; text up to 128 bytes) to the other hubs of this project (or to one hub). hub.net.send(name, value)",
  },
  net_on_message: {
    message: "when I receive message %1 %2 %3",
    tooltip: "Runs every time another hub of this project sends this message, in its own thread. Inside it, 'message value' and 'sender hub' tell what came and from where. hub.net.on(name)",
  },
  net_message_value: {
    message: "message value",
    tooltip: "Inside \"when I receive message\": the value sent with the message (None when it had none).",
  },
  net_message_sender: {
    message: "sender hub",
    tooltip: "Inside \"when I receive message\": the name of the hub that sent the message.",
  },
  net_received: {
    message: "message %1 received?",
    tooltip: "True if this message came since the last time you asked (asking clears it). hub.net.received(name)",
  },
  net_last_value: {
    message: "last value of message %1",
    tooltip: "The value of the last such message this hub got (None when none came yet). hub.net.last(name)",
  },
  net_wait: {
    message: "wait for message %1",
    tooltip: "Wait until another hub sends this message. hub.net.wait(name)",
  },
  net_wait_timeout: {
    message: "message %1 came within %2 ms?",
    tooltip: "Wait for this message at most so many milliseconds: True when it came, False when the time ran out. hub.net.wait(name, ms)",
  },
  net_hub_name: {
    message: "this hub's name",
    tooltip: "The name other hubs see as the sender and use to send to this hub. Rename hubs in the Devices tab. hub.net.name()",
  },
  pin_number: {
    message: "%1",
    tooltip: "A GPIO pin of the device.",
  },
  pin_number_adc: {
    message: "%1",
    tooltip: "A GPIO pin of the device that can read analog values.",
  },
  pin_write: {
    message: "set pin %1 to %2",
    tooltip: "Make the pin an output and set it high (3.3 V) or low (0 V).",
  },
  pin_write_value: {
    message: "set pin %1 to %2",
    tooltip: "Make the pin an output: high when the value is true (or not 0), else low.",
  },
  pin_toggle: {
    message: "toggle pin %1",
    tooltip: "Make the pin an output and flip it: high becomes low and low becomes high.",
  },
  pin_input_mode: {
    message: "make pin %1 an input with %2",
    tooltip: "Pull-up: the pin reads high until something connects it to ground (a button to GND). Pull-down: it reads low until connected to 3.3 V.",
  },
  pin_read: {
    message: "pin %1 is high?",
    tooltip: "Read the pin as an input: true when it is high. Uses the pull set with 'make pin an input' (none if never set).",
  },
  pin_analog_read: {
    message: "analog value of pin %1 in %2",
    tooltip: "Measure the voltage on an analog pin: 0–4095 (0 V – about 3.1 V), or millivolts.",
  },
  pin_pwm: {
    message: "set PWM on pin %1 frequency %2 Hz duty %3 %",
    tooltip: "Switch the pin on and off FREQ times a second, on for DUTY % of each period (dims an LED, drives a servo or buzzer).",
  },
  pin_pwm_off: {
    message: "stop PWM on pin %1",
    tooltip: "Stop PWM on the pin.",
  },
  options: {
    BTN: {
      "center": "center",
      "up": "up",
      "down": "down",
      "left": "left",
      "right": "right",
    },
    AXIS: {
      "pitch": "pitch",
      "yaw": "yaw",
      "roll": "roll",
    },
    COLOR: {
      "BLACK": "black",
      "PINK": "pink",
      "PURPLE": "purple",
      "BLUE": "blue",
      "LIGHTBLUE": "light blue",
      "CYAN": "cyan",
      "GREEN": "green",
      "YELLOW": "yellow",
      "ORANGE": "orange",
      "RED": "red",
      "WHITE": "white",
      "NONE": "none",
    },
    STATE: {
      "on": "on",
      "off": "off",
    },
    PROFILE: {
      "0": "gentle",
      "1": "fast",
    },
    PART: {
      "MAIN": "colour",
      "BG": "background",
    },
    SHOW: {
      "SHOW": "show",
      "HIDE": "hide",
    },
    LEVEL: {
      "1": "high",
      "0": "low",
    },
    PULL: {
      "PULL_UP": "pull-up",
      "PULL_DOWN": "pull-down",
      "NONE": "no pull",
    },
    UNIT: {
      "mv": "millivolts",
    },
  },
} as const;
