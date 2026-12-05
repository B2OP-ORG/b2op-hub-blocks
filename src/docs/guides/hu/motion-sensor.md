# Mozgásérzékelő

A hub tudja, hogyan van megdöntve és merre néz. Ezt a `hub.imu` segítségével olvashatod ki.

```python
import hub, time

while True:
    print("bólintás", hub.imu.pitch, "dőlés", hub.imu.roll, "legyezés", hub.imu.yaw)
    time.sleep_ms(100)
```

- **pitch** (bólintás) — az orra fel vagy le néz
- **roll** (dőlés) — balra vagy jobbra billen
- **yaw** (legyezés) — merre néz, mint egy iránytű

Mindhárom fokban megadott szög -180 és 180 között.

A hub változatától függően a mozgásérzékelő chip BNO085, BNO055 (v1.1.0-s hub) vagy LSM6DSL. A kódodban mind ugyanúgy működik. A BNO chipekben beépített iránytű van, így a yaw nem mozdul el; az LSM6DSL-en a yaw idővel lassan elcsúszik.

## Várd meg, amíg kész

Közvetlenül indulás után tartsd mozdulatlanul a hubot körülbelül két másodpercig:

```python
while not hub.imu.calibrated:
    time.sleep_ms(50)
hub.imu.reset()      # „amerre most nézek, az a 0”
```

::: api hub.imu.calibrated

::: api hub.imu.reset

## Rázás és pörgés

- `hub.imu.acceleration` — milyen erősen lökik a hubot, a gravitációval együtt.
- `hub.imu.gyro_rate` — milyen gyorsan pörög.

Mindkettőnek van `x`, `y` és `z` része:

```python
a = hub.imu.acceleration
if a.length() > 2000:        # több mint kétszeres gravitáció
    print("Hűha, egy rázás!")
```

Az egyes irányok nyers értékeihez a `hub.accelerometer.getX()` / `hub.gyro.getZ()` is használható.

## Nagyobb pontosság

::: api hub.imu.start_calibration

::: api hub.imu.save_calibration
