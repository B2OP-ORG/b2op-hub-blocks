# Grove / I2C modulok

A hub **Grove** csatlakozójával további szenzorokat és modulokat köthetsz rá, amelyek *I2C*-n kommunikálnak (a legtöbb Grove-modul ilyen). Ehhez a `hub.i2c` kell.

## Mi van csatlakoztatva?

```python
import hub
print([hex(a) for a in hub.i2c.scan()])
```

Minden modulnak van egy **címe** (egy szám, például `0x68`). A `scan()` felsorolja azokat a címeket, amelyek válaszoltak.

## Beszélgetés egy modullal

A legtöbb modul számozott *regiszterekkel* működik — kis memóriarekeszekkel, amelyeket olvasol és írsz:

```python
ADDR = 0x68
who = hub.i2c.readfrom_mem(ADDR, 0x75, 1)     # 1 bájt olvasása a 0x75 regiszterből
hub.i2c.writeto_mem(ADDR, 0x6B, b"\x00")      # 0 írása a 0x6B regiszterbe
```

Hogy melyik regisztereket kell használni, az a modul adatlapjában áll — vagy keress hozzá MicroPython-könyvtárat.

A *Grove i2c mpu6050* példa (a **Példák** között) egy teljes program egy mozgásérzékelő-modulhoz.

## Sebesség

```python
import machine
machine.I2C(hub.board.HUB_I2C_MODULE_BUS, freq=100_000)    # lassabb, hosszú kábelekhez
```

Ez magát a `hub.i2c`-t állítja át. Az 1.0-s hubon a `hub.board.HUB_I2C_MODULE_BUS` helyére `0`-t írj.

A `hub.i2c` egy szokásos MicroPython `machine.I2C`, így bármelyik MicroPython I2C-útmutató vagy -könyvtár működik vele.

Ha egy modul nem válaszol, `OSError` hibát kapsz — ellenőrizd a kábelt és a címet.
