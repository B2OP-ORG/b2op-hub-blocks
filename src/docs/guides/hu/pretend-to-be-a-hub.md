# LEGO-hub utánzása (haladó)

A hubod utánozhat egy LEGO-hubot, így a hivatalos LEGO-alkalmazások Bluetooth-on csatlakozhatnak hozzá, és vezérelhetik, amit beledugsz.

```python
import lpf2, hub

emu = lpf2.hub_emulation()
emu.setUseBuiltInDevices(False)
emu.setName("MyHub")
emu.setBatteryLevel(80)

# Az alkalmazás használhatja az A–D portokat
emu.attachPort(0, hub.ports.A)
emu.attachPort(1, hub.ports.B)
emu.attachPort(2, hub.ports.C)
emu.attachPort(3, hub.ports.D)

emu.start()
```

::: api lpf2.hub_emulation.attachPort

Az emuláció futás közben életben tartja a csatolt portokat, így nem kell saját változókban tárolnod őket.

::: api lpf2.hub_emulation.setUseBuiltInDevices

## Futás közben

```python
emu.setBatteryLevel(72)
emu.setButtonState(lpf2.button_state.PRESSED)
emu.setAlert(lpf2.alerts.LOW_BATTERY, True)
```

Leállítás: `emu.stop()`.

[Szimulált eszközöket](doc:guide:virtual-ports) is csatolhatsz — ilyenkor az alkalmazás a saját Python-kódodat vezérli.

A *Hub emu* példa (a **Példák** között) egy teljes program.
