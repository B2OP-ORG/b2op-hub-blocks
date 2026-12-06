import type { Section } from "../../types";

// Block texts. Keep every %N (order may change); Python names and code stay unchanged.
export const blocks = {
  when_program_starts: {
    message: "amikor a program elindul %1 %2",
    tooltip: "Egyszer fut le, amikor a program elindul, az „ismételd örökké” előtt. Ide jönnek a kezdő beállítások: jelenet megjelenítése, a mozgásérzékelő nullázása, kezdőértékek beállítása.",
  },
  program_forever: {
    message: "ismételd örökké %1 %2",
    tooltip: "Újra és újra lefut, miután az „amikor a program elindul” befejeződött, amíg a programot le nem állítják. Minden kör után rövid szünet (10 ms) jön, kivéve, ha az utolsó blokk egy „várj”.",
  },
  hub_wait: {
    message: "várj %1 másodpercet",
    tooltip: "Várakozás a megadott másodpercig (time.sleep hívás).",
  },
  hub_quit: {
    message: "lépj ki a programból",
    tooltip: "Kilép a programból. A futtató a Kész képernyőt mutatja.",
  },
  hub_led_color: {
    message: "hub LED színe legyen %1",
    tooltip: "A hub beépített LED-jét egy színre állítja (színindex, pl. egy „szín” blokkból vagy színszenzorból).",
  },
  hub_led_rgb: {
    message: "hub LED piros %1 zöld %2 kék %3",
  },
  hub_button_pressed: {
    message: "%1 gomb lenyomva?",
  },
  on_button_pressed: {
    message: "amikor a(z) %1 gombot megnyomják %2 %3",
    tooltip: "Eseményblokk. A tartalma saját szálon fut a kiválasztott gomb minden megnyomásakor (ha futás közben újra megnyomják, egy újabb példány indul). Regisztrálás: `hub.buttons.on(name)`.",
  },
  hub_stop_callbacks: {
    message: "állítsd le az összes gomb- és üzenetszkriptet",
    tooltip: "Leállít minden még futó „amikor a gombot megnyomják” és „amikor megkapom az üzenetet” szkriptet (hub.stop_callbacks()). Ilyen szkriptből hívva a többit állítja le. A következő gombnyomáskor / üzenetnél újra futnak.",
  },
  hub_imu_axis: {
    message: "IMU %1",
  },
  hub_imu_reset: {
    message: "IMU nullázása",
  },
  hub_poweroff: {
    message: "kapcsold ki a hubot",
  },
  color_literal: {
    message: "szín %1",
  },
  motor_start_speed: {
    message: "motor %1: indítsd %2 sebességgel",
  },
  motor_start_power: {
    message: "motor %1: indítsd %2 teljesítménnyel",
  },
  motor_stop: {
    message: "motor %1: állítsd le",
  },
  motor_run_for_time: {
    message: "motor %1: forgasd %2 ms-ig %3 sebességgel",
  },
  motor_run_for_degrees: {
    message: "motor %1: forgasd %2 fokot %3 sebességgel",
  },
  motor_goto_position: {
    message: "motor %1: menj a(z) %2 pozícióba %3 sebességgel",
  },
  motor_reset_encoder: {
    message: "motor %1: enkóder nullázása",
  },
  color_get_color: {
    message: "szín itt: %1",
  },
  color_get_reflectivity: {
    message: "fényvisszaverés itt: %1",
  },
  color_get_rgb: {
    message: "RGB itt: %1",
  },
  color_set_light: {
    message: "színszenzor %1 fény L1 %2 L2 %3 L3 %4",
  },
  distance_get: {
    message: "távolság itt: %1",
  },
  distance_set_light: {
    message: "távolságszenzor %1 fény L1 %2 L2 %3 L3 %4 L4 %5",
  },
  color_distance_get_color: {
    message: "szín+távolság szenzor: szín itt: %1",
  },
  color_distance_get_distance: {
    message: "szín+távolság szenzor: távolság itt: %1",
  },
  hub_imu_accel: {
    message: "gyorsulás %1 (mG)",
  },
  hub_imu_gyro: {
    message: "forgási sebesség %1 (fok/s)",
  },
  hub_imu_calibrated: {
    message: "IMU kalibrálva?",
  },
  hub_log_level: {
    message: "naplózási szint: %1",
    options: {
      LEVEL: { "0": "hiba", "1": "figyelmeztetés", "2": "információ", "3": "hibakeresés" },
    },
  },
  hub_lcd_backlight: {
    message: "LCD háttérvilágítás %1",
  },
  hub_lcd_backlight_duty: {
    message: "LCD háttérvilágítás kitöltése %1",
  },
  port_disable: {
    message: "%1 port letiltása",
    tooltip: "Letiltja a port LPF2-meghajtóját, hogy a lábai másra is használhatók legyenek (pl. NeoPixel).",
  },
  port_enable: {
    message: "%1 port engedélyezése",
    tooltip: "Újra engedélyezi a port LPF2-meghajtóját egy korábbi disable() után.",
  },
  hub_lcd_fill: {
    message: "LCD kitöltése RGB565 %1",
  },
  motor_set_acc_time: {
    message: "motor %1: gyorsítási idő %2 ms, profil %3",
  },
  motor_set_dec_time: {
    message: "motor %1: lassítási idő %2 ms, profil %3",
  },
  basic_motor_power: {
    message: "egyszerű motor %1 teljesítmény %2",
    tooltip: "Enkóder nélküli motorokhoz (vonatmotor, sima DC). Csak teljesítmény.",
  },
  motor_get_position: {
    message: "motor %1 pozíciója",
  },
  motor_get_speed: {
    message: "motor %1 sebessége",
  },
  lvgl_screen_bg: {
    message: "képernyő háttere legyen %1",
    tooltip: "Hexa szín, pl. 0xFF0000 a piros.",
  },
  lvgl_clear_screen: {
    message: "töröld a képernyőt",
  },
  lvgl_label: {
    message: "írd ki: %1 x %2 y %3",
  },
  lvgl_rect: {
    message: "téglalap x %1 y %2 sz %3 m %4 szín %5",
  },
  lvgl_circle: {
    message: "kör x %1 y %2 átmérő %3 szín %4",
  },
  lvgl_line: {
    message: "vonal innen: x %1 y %2 ide: x %3 y %4 szín %5 vastagság %6",
  },
  lvgl_update_screen: {
    message: "frissítsd a képernyőt",
    tooltip: "Újrarajzolja a képernyőt, és kezeli a jelenetek gombnyomásait. A képernyő csak akkor változik, amikor ez fut. A ciklusok (és az „ismételd örökké”) minden kör végén megteszik ezt, ha a program használja a képernyőt; ezzel kör közben is frissítheted.",
  },
  lvgl_no_screen_update: {
    message: "ne frissítsd a képernyőt ebben a ciklusban",
    tooltip: "Tedd közvetlenül egy ciklusba (vagy az „ismételd örökké” blokkba), hogy ne frissítse a képernyőt minden kör végén. A benne lévő ciklusok továbbra is frissítik. A „frissítsd a képernyőt” blokkal te magad frissítheted.",
  },
  lvgl_hex_color: {
    message: "hexa szín %1",
  },
  neopixel_init: {
    message: "%1 legyen NeoPixel a(z) %2 port %3 lábán, darabszám %4",
    tooltip: "Letiltja a portot, és NeoPixel LED-szalagot hoz létre a port kiválasztott lábán. Az „amikor a program elindul” blokkba tedd.",
  },
  neopixel_init_pin: {
    message: "%1 legyen NeoPixel a(z) %2 lábon, darabszám %3",
    tooltip: "NeoPixel LED-szalagot hoz létre, amelynek adatvonala az eszköz egyik GPIO-lábán van. Az „amikor a program elindul” blokkba tedd.",
  },
  neopixel_set_rgb: {
    message: "%1 %2. pixele legyen R %3 G %4 B %5",
    tooltip: "Egy pixel beállítása (0 = az első). A „frissítés” után látszik.",
  },
  neopixel_set_hsv: {
    message: "%1 %2. pixele legyen árnyalat %3 telítettség %4 fényerő %5",
    tooltip: "Árnyalat/telítettség/fényerő, mindegyik 0,0–1,0. Az árnyalat körbefordul. A „frissítés” után látszik.",
  },
  neopixel_fill: {
    message: "%1 kitöltése R %2 G %3 B %4",
    tooltip: "Minden pixel egy színre. A „frissítés” után látszik.",
  },
  neopixel_clear: {
    message: "%1 törlése",
    tooltip: "Minden pixelt feketére állít és kiírja.",
  },
  neopixel_rainbow: {
    message: "szivárvány: %1 kezdő árnyalat %2 lépés %3 telítettség %4 fényerő %5",
    tooltip: "HSV-szivárványt rajzol a szalagra és kiírja. Értékek: 0,0–1,0.",
  },
  neopixel_write: {
    message: "%1 frissítése",
    tooltip: "A pufferelt pixelértékek kiküldése a szalagra.",
  },
  neopixel_length: {
    message: "%1 pixeleinek száma",
  },
  raw_python: {
    message: "nyers Python-kód",
    tooltip: "Szó szerinti Python. Python-projekt blokkokká alakításakor jön létre; a forrást Python módban szerkeszd.",
  },
  raw_python_expr: {
    message: "%1",
    tooltip: "Szó szerinti Python-érték. Python-projekt blokkokká alakításakor jön létre; a forrást Python módban szerkeszd.",
  },
  python_import: {
    message: "%1",
    tooltip: "Python import (pl. `import math` vagy `from machine import Pin`). A program elejére kerül.",
  },
  remote_get_number: {
    message: "távirányító %1",
    tooltip: "Egy szám típusú vezérlő jelenlegi értéke a távirányítóban.",
  },
  remote_get_bool: {
    message: "távirányító %1",
    tooltip: "Egy be/ki vezérlő jelenlegi értéke a távirányítóban.",
  },
  remote_get_text: {
    message: "távirányító %1",
    tooltip: "Egy szöveges vezérlő jelenlegi értéke a távirányítóban.",
  },
  remote_set_indicator: {
    message: "távirányító %1 legyen %2",
    tooltip: "Érték megjelenítése a távirányító egyik kijelzőjén, vagy egy vezérlő beállítása (a távirányítóban is elmozdul).",
  },
  scene_show: {
    message: "jelenítsd meg a(z) %1 jelenetet",
    tooltip: "Megjeleníti a jelenetet (minden más eltűnik a képernyőről), és a hub gombjai az elemeit kezelik.",
  },
  scene_hide: {
    message: "rejtsd el a(z) %1 jelenetet",
    tooltip: "Elrejti a jelenetet.",
  },
  scene_is_shown: {
    message: "%1 jelenet látható",
    tooltip: "Igaz, amíg a jelenet látható.",
  },
  scene_set_text: {
    message: "%1 szövege legyen %2",
    tooltip: "Felirat, gomb, jelölőnégyzet, szövegdoboz vagy QR-kód szövegének módosítása.",
  },
  scene_set_value: {
    message: "%1 értéke legyen %2",
    tooltip: "Sáv / ív / csúszka: az érték. Görgető / legördülő lista: a kiválasztott elem (0 = az első). Fülek: az aktív fül.",
  },
  scene_get_value: {
    message: "%1 értéke",
    tooltip: "Sáv / ív / csúszka: az érték. Menülista / görgető / legördülő lista: a kiválasztott elem (0 = az első, -1 = nincs). Fülek: az aktív fül.",
  },
  scene_selected_text: {
    message: "%1 kiválasztott szövege",
    tooltip: "Egy menülista, görgető, legördülő lista kiválasztott elemének vagy az aktív fülnek a szövege.",
  },
  scene_set_items: {
    message: "%1 elemei legyenek %2",
    tooltip: "Egy menülista, görgető vagy legördülő lista lehetőségeinek cseréje egy szöveglistára.",
  },
  scene_set_checked: {
    message: "%1 bekapcsolva %2",
    tooltip: "Jelölőnégyzet bejelölése / törlése, kapcsoló átállítása, vagy LED be- / kikapcsolása.",
  },
  scene_is_checked: {
    message: "%1 be van kapcsolva",
    tooltip: "Igaz, ha a jelölőnégyzet be van jelölve / a kapcsoló be van kapcsolva.",
  },
  scene_set_color: {
    message: "%2 %1 legyen %3",
    tooltip: "Szín: a szöveg / jelző / vonal / LED színe (mint a jelenetszerkesztőben). Háttér: az elem háttere.",
  },
  scene_set_visible: {
    message: "%2 %1",
    tooltip: "Egy jelenet egy elemének megjelenítése vagy elrejtése.",
  },
  scene_move: {
    message: "mozgasd %1 elemet ide: x %2 y %3",
    tooltip: "Elem mozgatása (helyzete a szülőjén belül, pixelben).",
  },
  scene_focus: {
    message: "fókusz ide: %1",
    tooltip: "A gombfókuszt erre az elemre viszi (a jelenetének láthatónak kell lennie).",
  },
  scene_chart_add: {
    message: "add hozzá: %1 a(z) %2 diagramhoz",
    tooltip: "Érték hozzáadása a diagram jobb széléhez (a legrégebbi kigördül).",
  },
  scene_chart_points: {
    message: "%1 diagram pontjainak száma legyen %2",
    tooltip: "Hány pontot / oszlopot mutasson a diagram (legalább 2).",
  },
  scene_on_event: {
    message: "amikor %1 elemet használják %2 %3",
    tooltip: "Akkor fut, amikor az elemet a hub gombjaival használják: gombot nyomnak meg, menüelemet / görgető- vagy listaelemet / fület választanak, csúszkát mozgatnak, jelölőnégyzetet vagy kapcsolót váltanak. Kell hozzá egy ciklus, amely folyamatosan frissíti a képernyőt.",
  },
  scene_event_index: {
    message: "választott elem sorszáma",
    tooltip: "Az „amikor … elemet használják” blokkon belül: a választott menüelem / lehetőség / fül (0 = az első).",
  },
  scene_event_text: {
    message: "választott elem szövege",
    tooltip: "Az „amikor … elemet használják” blokkon belül: a választott menüelem / lehetőség / fül szövege.",
  },
  scene_event_value: {
    message: "új érték",
    tooltip: "Az „amikor … elemet használják” blokkon belül: a csúszka értéke, vagy True / False jelölőnégyzetnél és kapcsolónál.",
  },
  net_send: {
    message: "küldd el a(z) %1 üzenetet, címzett: %2",
    tooltip: "Üzenet küldése a projekt többi hubjának (vagy egy hubnak). Lefutnak az „amikor megkapom az üzenetet” szkriptjeik. hub.net.send(name)",
  },
  net_send_value: {
    message: "küldd el a(z) %1 üzenetet %2 értékkel, címzett: %3",
    tooltip: "Üzenet küldése értékkel (szám, szöveg vagy True / False; szöveg legfeljebb 128 bájt) a projekt többi hubjának (vagy egy hubnak). hub.net.send(name, value)",
  },
  net_on_message: {
    message: "amikor megkapom a(z) %1 üzenetet %2 %3",
    tooltip: "Minden alkalommal lefut, amikor a projekt egy másik hubja elküldi ezt az üzenetet, saját szálon. Benne az „üzenet értéke” és a „küldő hub” mondja meg, mi jött és honnan. hub.net.on(name)",
  },
  net_message_value: {
    message: "üzenet értéke",
    tooltip: "Az „amikor megkapom az üzenetet” blokkon belül: az üzenettel küldött érték (None, ha nem volt).",
  },
  net_message_sender: {
    message: "küldő hub",
    tooltip: "Az „amikor megkapom az üzenetet” blokkon belül: az üzenetet küldő hub neve.",
  },
  net_received: {
    message: "megjött a(z) %1 üzenet?",
    tooltip: "True, ha ez az üzenet megjött azóta, hogy utoljára megkérdezted (a kérdés törli). hub.net.received(name)",
  },
  net_last_value: {
    message: "a(z) %1 üzenet utolsó értéke",
    tooltip: "A hubra legutóbb érkezett ilyen üzenet értéke (None, ha még nem jött). hub.net.last(name)",
  },
  net_wait: {
    message: "várj a(z) %1 üzenetre",
    tooltip: "Vár, amíg egy másik hub el nem küldi ezt az üzenetet. hub.net.wait(name)",
  },
  net_wait_timeout: {
    message: "megjött a(z) %1 üzenet %2 ms-on belül?",
    tooltip: "Legfeljebb ennyi ezredmásodpercig vár az üzenetre: True, ha megjött, False, ha lejárt az idő. hub.net.wait(name, ms)",
  },
  net_hub_name: {
    message: "ennek a hubnak a neve",
    tooltip: "Ez a név látszik küldőként a többi hubon, és ezzel lehet ennek a hubnak üzenni. A hubokat az Eszközök fülön nevezheted át. hub.net.name()",
  },
  pin_number: {
    message: "%1",
    tooltip: "Az eszköz egyik GPIO-lába.",
  },
  pin_number_adc: {
    message: "%1",
    tooltip: "Az eszköz egyik GPIO-lába, amely analóg értéket tud mérni.",
  },
  pin_write: {
    message: "%1 láb legyen %2",
    tooltip: "A lábat kimenetté teszi, és magasra (3,3 V) vagy alacsonyra (0 V) állítja.",
  },
  pin_write_value: {
    message: "%1 láb legyen %2",
    tooltip: "A lábat kimenetté teszi: magas, ha az érték igaz (vagy nem 0), egyébként alacsony.",
  },
  pin_toggle: {
    message: "%1 láb átkapcsolása",
    tooltip: "A lábat kimenetté teszi és átkapcsolja: a magasból alacsony, az alacsonyból magas lesz.",
  },
  pin_input_mode: {
    message: "%1 láb legyen bemenet, %2",
    tooltip: "Felhúzás: a láb magas, amíg valami a földre nem köti (gomb a GND-re). Lehúzás: alacsony, amíg 3,3 V-ra nem kötik.",
  },
  pin_read: {
    message: "%1 láb magas?",
    tooltip: "A láb beolvasása bemenetként: igaz, ha magas. A „láb legyen bemenet” blokkal beállított felhúzást használja (ha nem állítottad be, nincs).",
  },
  pin_analog_read: {
    message: "%1 láb analóg értéke, %2",
    tooltip: "Egy analóg láb feszültségének mérése: 0–4095 (0 V – kb. 3,1 V), vagy millivolt.",
  },
  pin_pwm: {
    message: "PWM a(z) %1 lábon, frekvencia %2 Hz, kitöltés %3 %",
    tooltip: "A lábat másodpercenként FREKVENCIA-szor be- és kikapcsolja, minden periódus KITÖLTÉS %-áig bekapcsolva (LED tompítása, szervó vagy hangjelző meghajtása).",
  },
  pin_pwm_off: {
    message: "PWM leállítása a(z) %1 lábon",
    tooltip: "Leállítja a PWM-et a lábon.",
  },
  options: {
    BTN: {
      "center": "középső",
      "up": "fel",
      "down": "le",
      "left": "bal",
      "right": "jobb",
    },
    AXIS: {
      "pitch": "pitch",
      "yaw": "yaw",
      "roll": "roll",
    },
    COLOR: {
      "BLACK": "fekete",
      "PINK": "rózsaszín",
      "PURPLE": "lila",
      "BLUE": "kék",
      "LIGHTBLUE": "világoskék",
      "CYAN": "türkiz",
      "GREEN": "zöld",
      "YELLOW": "sárga",
      "ORANGE": "narancs",
      "RED": "piros",
      "WHITE": "fehér",
      "NONE": "nincs",
    },
    STATE: {
      "on": "be",
      "off": "ki",
    },
    PROFILE: {
      "0": "lágy",
      "1": "gyors",
    },
    PART: {
      "MAIN": "színe",
      "BG": "háttere",
    },
    SHOW: {
      "SHOW": "megjelenítése",
      "HIDE": "elrejtése",
    },
    LEVEL: {
      "1": "magas",
      "0": "alacsony",
    },
    PULL: {
      "PULL_UP": "felhúzással",
      "PULL_DOWN": "lehúzással",
      "NONE": "felhúzás nélkül",
    },
    UNIT: {
      "mv": "millivoltban",
    },
  },
} satisfies Section<"blocks">;
