# How the app uses the hub protocol

The specification is `docs/source/hub/protocol.rst` in the firmware repo (`b2op-hub-micropython`): frames, message types, payloads, versions. This page only describes what the web app does with it. The code is `src/device/protocol/`; the desktop app does the same in `desktop/src/device/`.

## Numbers

Every number is defined once, in the firmware's `ports/b2op/app/ProtocolIds.h`. Its `make stubs` writes `protocol_ids.json`, and `npm run sync-fw` here copies that file and makes from it:

| File | For |
| --- | --- |
| `src/device/protocol/ids.ts` | the web app: `KIND`, `CmdId`, `FLAGS_*`, `REMOTE_OP`, `TRASH_OP`, `LIVE_OP`, `LIVE_FIELD` |
| `desktop/src/device/include/device/ProtocolIds.h` | the desktop app: the same as enums and `B2OP_KINDS` / `B2OP_COMMANDS` |
| `src/device/protocol/protocolIds.json` | tests: the version that introduced each number |

Never edit these three. A new message needs an entry in the feature tables of both apps, `src/device/protocolFeatures.ts` and `desktop/src/device/protocol/Features.cpp`. They do not compile without it, and `tests/protocol.spec.ts` and the checks in `Features.cpp` fail when a table and the firmware name different versions.

## Versions

- HELLO starts with the version. The app accepts major `SUPPORTED_PROTO_MAJOR` (1) from minor `MIN_PROTO_MINOR` (4) on; see `protoVersionError()`. Other hubs are refused with "update the hub firmware" or "update the app".
- `protocolFeatures.ts` says what each minor version has. `kinds` and `cmds` block requests that the hub does not know, with `UnsupportedFeatureError`; until HELLO everything is allowed. `flags` are capabilities that change how known messages may be used; until HELLO they are off.
- A minor version newer than the app knows counts as the newest known one.

## Streams

- UPLOAD, READ and CP run one at a time on each link. `HubProtocolV1.oneAtATime()` queues them, so the hub's `ERR "busy"` never comes from the app itself.
- The app sends ABORT whenever it gives up on a stream (cancel, timeout, bad chunk), otherwise the hub goes on sending.
- **Fast Bluetooth uploads** (`FAST_UPLOAD`, 1.1+): each DATA frame fits into one GATT write (`MTU − 3 − DATA_FRAME_OVERHEAD` file bytes, at most `UPLOAD_CHUNK`) and goes out with `writeFast`, a write without response. BlueZ can reorder such writes: whole frames may arrive in any order, but a frame split over several writes would arrive scrambled. At most `UPLOAD_WINDOW` bytes are sent past the last PROGRESS. Serial links, 1.0 hubs and Bluetooth before the MTU is known use 1 KiB chunks and acknowledged writes. See `uploadChunking()`.

## Bluetooth echo

Settings → Device → *Echo BLE traffic over USB* sends ECHO_BLE on serial connections, on connect and when toggled, and switches it off on disconnect. Frames with the `ECHO` flag go to the echo sink (`setEchoSink`), never to waiters or output sinks, because their SEQ belongs to the other host. The console shows them as `[BLE host→hub] …` / `[BLE hub→host] …`.

## Remote controls

- `remoteDefine()` and `remoteClear()` wait for OK. DEFINE entries are packed into frames of at most 480 payload bytes (`packRemote()`).
- `remoteSet()` streams with `NO_ACK`. A frame that fits into one GATT write goes out with `writeFast`, a bigger one with an acknowledged write. The hub drops a SET that is older than the last one it applied.
- `setRemoteSink()` gets the messages of the program, decoded. `HubProtocolV1` keeps their types, because a SET cannot be read without them. The hub sends all of them again after HELLO_REQ, so `requestHello()` first emits a local `clear`.

## Identity and time

- `DeviceClient.deviceName` / `.chipId` come from HELLO. `setName()` renames the hub. `board_name` is the hardware model, used to look up firmware updates.
- `b2opBleFilters()` (`transport/ble.ts`) finds hubs by the manufacturer data of their advert, and by the old name prefixes `B2OP` / `Hub` for firmware older than 1.3.
- `TransportInfo.id`: `BluetoothDevice.id` for Bluetooth, `usb:<vid>:<pid>#<n>` for serial, `mock:<chipId>` for the mock hub.
- `requestHello()` always sends the browser's local time (`encodeHelloReq()`), and the hub sets its clock from it. Older firmware ignores it.
