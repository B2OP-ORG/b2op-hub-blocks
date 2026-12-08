// Device-type architecture: a driver knows how to find and talk to one kind of
// device; an open device is a DeviceHandle made of optional capability facets.
// UI and run code look at which facets a handle has (program, files, live,
// remote, …) instead of at the device type, so other boards, other protocols
// and accessory devices (live data only) fit in by adding a driver.
// Only the B2OP hub driver exists today (b2opHub.ts).

import type { Transport, TransportKind } from "../transport/types";
import type {
  DirEntry, EchoFrame, ProgramEndInfo, ProgramStartInfo, RemoteDef, RemoteEvent, RemoteSetEntry, NetEvent,
} from "../protocol";
import type { ExecResult, UploadResult, UploadRunOptions } from "../deviceClient";
import type { BoardProfile, LiveSectionId } from "../boards";

// ── Identity ─────────────────────────────────────────────────────────────────

export interface DeviceModel {
  /** Hardware model, e.g. "B2OP Hub" (firmware-update lookup, board profile). */
  name: string;
  /** Hardware revision. */
  version: string;
  /** Firmware version string. */
  fw: string;
}

export interface DeviceIdentity {
  /** User-set friendly name ("" when the device has none). */
  friendlyName: string;
  /** Unique hardware id, e.g. the base MAC as 12 hex digits ("" when unknown). */
  chipId: string;
  /** Name the transport reports (BLE advert name, "USB vid:pid", …). */
  transportName: string;
  /** Transport-level id (see TransportInfo.id). */
  transportId?: string;
  model: DeviceModel;
  /** Driver-specific protocol version, when it has one (B2OP: HELLO proto_ver). */
  protocolVersion?: number;
}

// ── Events ───────────────────────────────────────────────────────────────────

/**
 * Everything a device reports on its own. Given once to `driver.open()` and
 * wired before the handshake, so nothing sent during it is lost. All optional:
 * a driver calls only those that apply.
 */
export interface DeviceListeners {
  onStdout?(text: string): void;
  onStderr?(text: string): void;
  onProgramStart?(info: ProgramStartInfo): void;
  onProgramEnd?(info: ProgramEndInfo): void;
  /** Remote-control program messages / program-set controls. */
  onRemote?(ev: RemoteEvent): void;
  /** hub.net messages the program sent / received (B2OP protocol 1.6+). */
  onNet?(ev: NetEvent): void;
  /** Debug echo of another link's traffic. */
  onEcho?(frame: EchoFrame): void;
  /** The link dropped (not called for disconnect() initiated here). */
  onDisconnect?(): void;
}

// ── Facets ───────────────────────────────────────────────────────────────────

/** Runs programs. Devices without it (accessories) can't be run targets or role-bound. */
export interface ProgramFacet {
  runFile(path: string): Promise<void>;
  stop(): Promise<void>;
  /** Run a snippet and return its output (REPL line). */
  exec(code: string): Promise<ExecResult>;
  isRunning(): boolean;
}

/** On-device file system (SD card). */
export interface FilesFacet {
  ls(path: string, opts?: { timeoutMs?: number }): Promise<DirEntry[]>;
  readFile(path: string, opts?: FileReadOptions): Promise<string>;
  readFileRaw(path: string, opts?: FileReadOptions): Promise<Uint8Array>;
  upload(path: string, bytes: Uint8Array, opts: UploadRunOptions): Promise<UploadResult>;
  mv(src: string, dst: string): Promise<void>;
  cp(src: string, dst: string, opts?: { signal?: AbortSignal }): Promise<void>;
  rm(path: string): Promise<void>;
  mkdir(path: string): Promise<void>;
}

export interface FileReadOptions {
  timeoutMs?: number;
  onProgress?: (done: number, total: number) => void;
  signal?: AbortSignal;
}

/** Partial live readings; maps merge per key. */
export interface LivePatch {
  /** `state` (pushed only): as hub.battery.state(), 0 unknown, 1 on battery, 2 charging, 3 full. */
  battery?: { mv: number; pct: number; state?: number };
  buttons?: Record<string, boolean>;
  /** Buttons pressed since the previous patch (pushed only; short presses between two reports included). */
  buttonPresses?: string[];
  orientation?: { pitch: number; yaw: number; roll: number };
  /** Port name → latest values of one mode. */
  sensorValues?: Record<string, number[]>;
  /** Port name → mode `sensorValues` came from. */
  sensorModes?: Record<string, number>;
  /** Port name → attached device type (0 = none). */
  portTypes?: Record<string, number>;
  /** Raw motion (pushed only, during a live session): mg and °/s. */
  motion?: { accel: [number, number, number]; gyro: [number, number, number]; calibrated: boolean };
}

/** Live sensor / state readings. */
export interface LiveFacet {
  /** Which Inspector sections the device fills (may be empty). */
  sections: readonly LiveSectionId[];
  /** True when the device pushes changes (hub LIVE stream); false = polled. */
  pushed: boolean;
  /**
   * Deliver readings to `emit` until the returned function is called. The
   * first subscriber starts the stream / polling, the last one stops it; each
   * new subscriber gets a fresh snapshot.
   */
  subscribe(emit: (patch: LivePatch) => void): () => void;
}

/**
 * Live mode: the editor runs the program (Pyodide) and drives the hub. The hub
 * treats a session like a running program (PROG_START / PROG_END, its stop
 * button ends it).
 */
export interface LiveRunFacet {
  /** Start a session named `name` (the file's path on the hub). */
  begin(name: string): Promise<void>;
  /** End it; `ok` false = the program failed (`message` shown on the hub). */
  end(ok?: boolean, message?: string): Promise<void>;
  /** Binary hardware command: [CmdId][args…] → reply payload. */
  cmd(payload: Uint8Array): Promise<Uint8Array>;
  /** Python statements in the session's context on the hub. */
  exec(code: string): Promise<void>;
  /** One Python expression on the hub → its repr. */
  eval(expr: string): Promise<string>;
}

/** Remote-control values (the B2OP `remote` module). Events arrive via DeviceListeners.onRemote. */
export interface RemoteFacet {
  define(defs: RemoteDef[]): Promise<void>;
  set(entries: RemoteSetEntry[], opts?: { ack?: boolean }): Promise<void>;
  clear(ids?: number[]): Promise<void>;
}

/** The device stores a friendly name. */
export interface NamingFacet {
  /** Longest name in UTF-8 bytes. */
  maxBytes: number;
  /** Rename; "" restores the device's default. Resolves to the name now in use. */
  setName(name: string): Promise<string>;
}

/** Firmware-update information. */
export interface FirmwareFacet {
  /** Newer firmware available for this device, or null (up to date, dev build, unknown model or catalog unreachable). */
  latestVersion(): Promise<string | null>;
}

/** Mirrors another link's traffic for debugging (B2OP: BLE echo over USB). Frames arrive via onEcho. */
export interface EchoFacet {
  set(enabled: boolean): Promise<boolean>;
}

// ── Handle + driver ──────────────────────────────────────────────────────────

/** An open device. A facet is present exactly when the device supports it. */
export interface DeviceHandle {
  readonly driverId: string;
  readonly transport: Transport;
  /** Mutable: naming.setName() updates friendlyName. */
  readonly identity: DeviceIdentity;
  /** Board layout (ports, buttons, live sections); null for devices without one. */
  readonly profile: BoardProfile | null;
  readonly program?: ProgramFacet;
  readonly files?: FilesFacet;
  readonly live?: LiveFacet;
  /** Present when the device can run live-mode sessions (B2OP protocol ≥ 1.7). */
  readonly liveRun?: LiveRunFacet;
  readonly remote?: RemoteFacet;
  readonly naming?: NamingFacet;
  readonly firmware?: FirmwareFacet;
  readonly echo?: EchoFacet;
  /** Close the link. `leaveRunning`: don't stop the device's program (it was only identified). */
  disconnect(opts?: { leaveRunning?: boolean }): Promise<void>;
}

export interface DriverOpenOptions {
  listeners?: DeviceListeners;
  /** B2OP: ask for BLE echo over USB after connecting. */
  bleEchoOverUsb?: () => boolean;
}

export interface DeviceDriver {
  /** Stable id, e.g. "b2op-hub". */
  readonly id: string;
  /** Shown in menus ("B2OP Hub"). */
  readonly label: string;
  /** Links the device can use. */
  readonly transports: readonly TransportKind[];
  /** Web Bluetooth chooser filters; `name` = only devices with that name / prefix. */
  bleFilters?(opts: { name?: string }): BluetoothLEScanFilter[];
  /** GATT services to unlock (merged across drivers). */
  readonly bleOptionalServices?: readonly BluetoothServiceUUID[];
  /** Web Serial chooser filters; none = any port. */
  readonly serialFilters?: readonly SerialPortFilter[];
  /** Whether this driver handles the device the user picked (transport already connected). */
  matches(transport: Transport): boolean;
  /**
   * Claims devices it can't positively identify (e.g. any BLE device the
   * chooser listed). Catch-all drivers are asked after the specific ones.
   */
  readonly catchAll?: boolean;
  /**
   * Handshake with a connected transport and build the handle. Rejects
   * (transport left for the caller to close) when the device doesn't answer
   * or speaks an unsupported version.
   */
  open(transport: Transport, opts?: DriverOpenOptions): Promise<DeviceHandle>;
}
