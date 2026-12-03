# Hub Communication Protocol (HubProtocol)

Custom side-channel over the same byte stream (BLE NUS / USB CDC). Replaces the raw MicroPython REPL entirely for all web-app operations. The device disables `micropython.kbd_intr(-1)` at boot so control bytes on stdin are NOT interpreted as REPL commands — they belong to HubProtocol.

> The authoritative wire spec is the firmware's `docs/source/hub/protocol.rst`
> (binary framing, `src/device/protocol/`). Sections 1–7 below describe the
> original design and are partly outdated.

---

## Protocol v1.x — per-link sessions (current: 1.5.0)

**Versioning.** HELLO starts with `proto_ver` as one big-endian u32: `major<<24 | minor<<16 | patch` (patch = low 16 bits); 1.0.0 = `0x01000000`. The app accepts any device whose major equals `SUPPORTED_PROTO_MAJOR` (1) — see `protoVersionError()`. Firmware from before 1.0.0 sent a single `proto_ver` byte (2–4); it is detected as version 0 and refused with "update the hub firmware". What a device supports comes from the per-minor table in `src/device/protocolFeatures.ts`: `kinds` and `cmds` gate requests (all allowed until HELLO), `flags` are capabilities that change how existing messages may be used (all off until HELLO) — currently `FAST_UPLOAD` (minor ≥ 1). Minor 2 adds the `REMOTE` kind; minor 3 adds device identity.

- **Separate links.** USB CDC and BLE NUS are independent sessions on the hub. A request is answered only on the link it came from; STDOUT, PROG_START and PROG_END go to both. The sessions share only the runner (pending RUN / EXEC, program running).
- **One stream per link.** While a link runs an UPLOAD, READ or CP, any other stream request on it gets `ERR "busy"`. RUN / EXEC get `"busy"` while the runner is taken. `HubProtocol.oneAtATime()` queues every stream (all kinds), so the app never hits it.
- **USB output buffered by frame.** The hub queues whole frames for USB and drops whole frames when the host is not reading, so the serial byte stream never contains a partial frame.
- **BLE echo (USB only).** `ECHO_BLE` (kind `0x1C`, payload `[enable:u8]`, reply `OK [enabled:u8]`) makes the hub copy every BLE frame to USB with FLAGS bit 1 `ECHO` (`0x02`), plus bit 2 `ECHO_RX` (`0x04`) for host→hub frames. `HubProtocol` routes these to the echo sink (`setEchoSink`) and never to waiters or stdout sinks (their SEQ belongs to the BLE host). Settings → Device → *Echo BLE traffic over USB* turns it on for serial connections (sent on connect and when toggled; switched off again on disconnect). The console shows each frame as `[BLE host→hub] …` / `[BLE hub→host] …`.
- **Fast BLE uploads (`FAST_UPLOAD` flag, hub ≥ 1.1).** UPLOAD DATA frames are sized so each one fits a single GATT write (`chunk = MTU − 3 − DATA_FRAME_OVERHEAD`, ≤ `UPLOAD_CHUNK`) and sent with `writeFast` (BLE `writeValueWithoutResponse`) — many frames per connection interval instead of one acknowledged ~MTU write each (~3.4 KiB/s before). A frame split over several without-response writes can be reordered by BlueZ and arrive scrambled; whole frames reordered or duplicated are safe (DATA offsets + the hub's 32-chunk reorder window). Flow control is unchanged: ≤ `UPLOAD_WINDOW` (4 KiB) past the last PROGRESS, which fits the hub's 8 KiB BLE RX ring. Hubs without the flag (1.0.x: 4 KiB ring, 8-chunk window), serial links and BLE before the MTU handshake keep 1 KiB chunks over acknowledged `write` — see `HubProtocolV1.uploadChunking()`.
- **NO_ACK honoured (hub ≥ 1.2).** FLAGS bit 0 `NO_ACK` now means the hub sends no reply at all (also no deferred EXEC OK / ERR); it is ignored on UPLOAD / READ / CP / DATA. Older firmware replied anyway. The app never registers a waiter for NO_ACK frames, so both behave the same here.
- **REMOTE (kind `0x1D`, hub ≥ 1.2).** Live values for the `remote` Python module. Payload `[op:u8][entries…]`: DEFINE `0x01` `[id][type][name_len][name]…`, SET `0x02` `[id][value]…`, CLEAR `0x03` `[id]…` (none = all). Types: 0 Int (`i32` BE), 1 Float (`f32` LE), 2 Bool (`u8`), 3 Str (`[len:u8][UTF-8]`, ≤ 255 bytes); names 1–32 bytes. Host → hub = *controls* (read by programs as `remote.<name>`); hub → host = *program messages* (`remote.create_message` / `remote.send`), sent unsolicited (SEQ `0xFF`) with the same encoding; separate id spaces.
  - `HubProtocolV1.remoteDefine()` / `remoteClear()` are acknowledged; DEFINE entries are packed into frames of ≤ 480 payload bytes (`packRemote()`).
  - `remoteSet()` streams with FLAGS `NO_ACK`: a frame that fits one GATT write (`≤ MTU − 3`) goes as one `writeFast` (BLE write-without-response), bigger ones use acknowledged `write`. The hub skips a SET whose SEQ is not newer than the last applied one on that link (reordered writes can't override newer values); DEFINE / CLEAR / HELLO_REQ restart that ordering.
  - Failsafe: when the link that last wrote a control drops, its value returns to the type default on the hub (names and types stay).
  - Program messages: `setRemoteSink()` receives decoded `RemoteEvent`s (`define` / `set` / `clear`). `HubProtocolV1` keeps the message id → type map needed to decode SET. After HELLO_REQ the hub resends every current message (DEFINE + SET), so `requestHello()` first emits a local `clear`. The hub sends CLEAR (empty) at program end.
  - Older hubs: the request is blocked locally with `UnsupportedFeatureError` (firmware < 1.2 would answer `ERR "unknown kind: 0x1d"`).
- **Device identity (hub ≥ 1.3).** HELLO appends `[device_name\0][chip_id\0]` after `fw_ver`: the user-set friendly name (≤ 29 bytes, also the BLE advertised name) and the factory base MAC as 12 upper-case hex digits. `parseHelloPayload` reads them when present (`""` on older hubs); `DeviceClient.deviceName` / `.chipId`. `board_name` stays the hardware model (firmware-update lookup).
  - CMD `0x23` `HUB_SET_NAME` `[name:utf8]` → `DATA [name:utf8]` (the name now in use; empty = back to the hub's default `"<board> XXXX"`); `DeviceClient.setName()`, blocked locally below 1.3. The hub stores the name in NVS and re-advertises under it without a restart.
  - BLE advert manufacturer data: company `0xFFFF`, then `"B2"`, then the last 3 MAC bytes. `b2opBleFilters()` (`transport/ble.ts`) filters on it plus the old `B2OP` / `Hub` name prefixes (pre-1.3 firmware); `b2opBleFilters(name)` lists only hubs named / prefixed `name`.
  - `TransportInfo.id`: BLE `BluetoothDevice.id`, serial `usb:<vid>:<pid>#<n>`, mock `mock:<chipId>`.
- **Host time (hub ≥ 1.5).** `requestHello()` sends HELLO_REQ with `[local_time_ms:u64 BE]` (`encodeHelloReq()`): the browser's local wall-clock time, ms since 1970-01-01 (`Date.now() − getTimezoneOffset()·60000`). The hub sets its clock from it, so file modification times (used by screenless boards to pick which `main.py` to autorun) and `time.localtime()` are real. Older firmware ignores the payload, so it is always sent. `MockTransport.hostTimeMs` records it.

---

## Overview

The protocol is designed around three needs:

1. **Binary-safe file upload** — source files may contain any byte sequence; length-prefixed payloads avoid delimiter collisions.
2. **Reliable program output streaming** — `OUT` and `STDERR` frames carry live stdout/stderr from the running program back to the browser console.
3. **Async stop** — `STOP` signals the runner to exit at the next safe checkpoint without killing the MicroPython runtime.

The same sub-protocol runs identically over BLE NUS and USB CDC. The web app picks the transport based on how the user connected.

---

## Connection flow

1. **Scan / select** — user picks a hub via Web Bluetooth (BLE) or Web Serial (USB).
2. **Connect** — transport opens; for BLE, ATT MTU is negotiated to ≥ 185 bytes.
3. **PING** — web sends `\x1ePING\n`; hub replies `\x1eOK PING\n`. Confirms protocol is live.
4. **MTU query** (BLE only) — web sends `\x1eMTU\n`; hub replies `\x1eOK MTU=<n>\n`. Web uses this to size upload chunks.
5. **Version check** — web uploads a probe or reads `/version.txt` to negotiate firmware feature flags (`fwVersion.ts`).
6. **Protocol ready** — `deviceClient` emits `connected`; UI enables Run / Upload buttons.

---

## 1. Transports

Two byte-pipe transports. Sub-protocol is identical on both.

### 1.1 BLE — Nordic UART Service (NUS)

| Role | UUID |
| --- | --- |
| Service | `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` |
| RX (host → device, WRITE) | `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` |
| TX (device → host, NOTIFY) | `6E400003-B5A3-F393-E0A9-E50E24DCCA9E` |

Firmware advertises the NUS service UUID and negotiates ATT MTU ≥ 185.

### 1.2 USB Serial (CDC)

ESP32-S3 native USB CDC. Baud 115200 8N1.

### 1.3 Firmware bridge

Firmware bridges the byte pipe to MicroPython `sys.stdin` / `sys.stdout`. No framing added by firmware. Framing below is applied by the on-device `main.py` protocol listener + web-side `HubProtocol` client.

---

## 2. Frame format

Delimiter: **`0x1E`** (ASCII Record Separator, RS). Any byte on the wire outside a frame is stdout (device → web) or discarded (web → device).

### 2.1 Web → Device

```text
\x1e RUN <path>\n                          launch runner.run_program(path)
\x1e UPLOAD <path> <length>\n<length bytes> write file (raw bytes follow header)
\x1e STOP\n                                sets runner._stop_flag; loop exits at next tick
\x1e READ <path>\n                         read file; reply DATA
\x1e PING\n                                health check
\x1e MTU\n                                 query effective ATT MTU (reply: OK MTU=<n>)
```

Header line is UTF-8 up to `\n`. For UPLOAD, exactly `<length>` raw bytes follow the header line — the device reads them via `sys.stdin.buffer.read` without further parsing (bytes may contain any value including 0x1E).

### 2.2 Device → Web

```text
\x1e OK <msg>\n                            control success
\x1e ERR <msg>\n                           control error (message = traceback or reason)
\x1e DATA <length> <msg>\n<length bytes>   binary reply (READ)
\x1e OUT <length>\n<length bytes>          stdout chunk (unsolicited, from sys.stdout)
\x1e STDERR <length>\n<length bytes>       stderr chunk (unsolicited, from sys.stderr)
<other bytes>                              stdout fallback (pre-redirect / raw REPL)
```

For RUN, the device replies `OK RUN <path>` immediately once the file is confirmed to exist, then streams program output as `OUT` / `STDERR` frames, then either `OK done <path>` or `ERR <traceback>` when the runner returns. Web pairs each control command with the next OK/ERR/DATA reply; OUT/STDERR frames are unsolicited and routed to console sinks.

`sys.stdout` and `sys.stderr` are redirected at boot (`main.py` → `protocol.install_stream_redirect()`) so `print()` and traceback output travel as framed OUT / STDERR chunks over every attached transport (USB CDC + BLE NUS). Payload is length-prefixed and binary-safe — literal `#FR:` inside output is not misparsed. The raw-bytes fallback remains for pre-redirect boot messages and for users on a raw REPL.

---

## 3. RUN semantics

- `runner.run_program(path)` sets up a `sys.modules["hub"]` shim exposing an `on` decorator.
- User code is executed at module scope. `@on("setup")` and `@on("loop")` registrations are captured.
- After module-scope execution, `setup()` runs once, then `loop()` runs repeatedly.
- The runner also polls `_stop_flag` (set by STOP frame) and center-button-held-2s to exit cleanly.
- On exit, hub button callbacks captured before the program ran are restored (menu resumes).

---

## 4. UPLOAD path allowlist

Client-side and device-side both reject:

- `/main.py`, `/boot.py`, `/boot.mpy`, `/runner.py` — always.
- Any path outside `/sd/` unless `settings.allowRoot` is enabled.

---

## 4a. MKDIR (binary frame kind `0x1A`)

Host → device, same frame layout and SEQ/ACK rules as `RM` (`0x19`).

- **Payload:** absolute path, UTF-8, no terminator (e.g. `/sd/my_project/lib`).
- **Semantics:** `mkdir -p`. Every missing segment is created from the root down. Reply `OK` (empty payload) when the path ends up as a directory, including when it already existed (idempotent). Reply `ERR <reason>` if a segment exists as a file (`not a directory: <seg>`) or `os.mkdir` raises (pass the OSError text through).
- **Path policy:** same allowlist as UPLOAD (see §4); reject empty/relative paths and `..` segments. Reply `ERR busy` while a user program is running, like the other FS ops.
- **Compatibility:** no `proto_ver` bump. Firmware without MKDIR answers `ERR unknown kind: 0x1a`; the web app then reports that the firmware must be updated (or the directory created manually). The web app only sends MKDIR for directories that `LS` shows are missing.
- **Used by:** project uploads, which mirror a project into `/sd/<project>/` including subfolders.

Reference implementation (MicroPython):

```python
def mkdir_p(path):
    cur = ""
    for seg in path.strip("/").split("/"):
        cur += "/" + seg
        try:
            if not (os.stat(cur)[0] & 0x4000):
                raise OSError("not a directory: " + cur)
        except OSError as e:
            if e.args and e.args[0] == 2:  # ENOENT
                os.mkdir(cur)
            else:
                raise
```

---

## 5. STOP semantics

STOP is asynchronous: it sets `runner._stop_flag`. The runner checks the flag before each loop iteration. Long `time.sleep_ms` calls inside `loop()` delay the response — programs should sleep in ≤ 100 ms chunks.

---

## 6. Firmware checklist

- [ ] Advertise NUS service UUID.
- [ ] Bridge NUS RX/TX ↔ MicroPython stdin/stdout.
- [ ] Bridge USB CDC ↔ same stdin/stdout.
- [ ] `main.py` calls `micropython.kbd_intr(-1)` before starting its protocol poller.
- [ ] `main.py` polls stdin in its idle loop via `uselect.poll(sys.stdin)`.
- [ ] `runner.py` shim: `_HubShim` + `on()` + `run_program(path, poll_stdin)`.

---

## 7. REPL is unavailable

Because `kbd_intr` is disabled and the device consumes control bytes as protocol frames, the classic MicroPython REPL is unusable while `main.py` runs. **Every program must be uploaded** — there is no way to run a snippet interactively. Web-app **Run** button uploads the current source to `/sd/<title>.py` then sends a RUN frame.
