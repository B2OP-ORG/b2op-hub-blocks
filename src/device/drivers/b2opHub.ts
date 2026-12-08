// The B2OP hub driver: a thin adapter from the DeviceClient (hub protocol v1)
// to a DeviceHandle with every facet the connected hub supports.

import { DeviceClient, MAX_DEVICE_NAME_BYTES } from "../deviceClient";
import { CmdId, ParseReply } from "../cmdHelpers";
import { NUS_SERVICE, b2opBleFilters } from "../transport/ble";
import { LIVE_BUTTONS, type LiveFrame } from "../protocol";
import { B2OP_HUB_PROFILE, profileFor, rememberBoardCaps, withCaps, type BoardProfile } from "../boards";
import { isDevBuild, isNewer } from "../fwVersion";
import { firmwareFor, loadFirmwareCatalog } from "../firmwareCatalog";
import type { Transport } from "../transport/types";
import type {
  DeviceDriver, DeviceHandle, DeviceIdentity, DriverOpenOptions, FirmwareFacet, LiveFacet, LivePatch,
} from "./types";

export const B2OP_DRIVER_ID = "b2op-hub";

/** Newest firmware for a board model / revision when newer than `fw` (never for dev builds; the catalog must be loaded). */
export function latestB2opFirmware(boardName: string, boardVersion: string, fw: string): string | null {
  if (!boardName || !boardVersion || !fw || isDevBuild(fw)) return null;
  const entry = firmwareFor(boardName, boardVersion);
  return entry && isNewer(entry.latestFwVersion, fw) ? entry.latestFwVersion : null;
}

/** B2OP hub handle. `client` is for code not yet moved to facets; new code uses the facets. */
export interface B2opHubHandle extends DeviceHandle {
  readonly client: DeviceClient;
}

export function isB2opHandle(h: DeviceHandle | null | undefined): h is B2opHubHandle {
  return !!h && h.driverId === B2OP_DRIVER_ID;
}

/** One polling round of the fallback poller; reports through `emit`, stops early once `alive()` is false. */
type PollRound = (emit: (patch: LivePatch) => void, alive: () => boolean) => Promise<void>;

/**
 * Live polling for hubs without the LIVE stream (protocol < 1.7): buttons +
 * orientation every round, port types (once) + values every 2nd round,
 * battery every 20th.
 */
function livePoller(client: DeviceClient, profile: BoardProfile): PollRound {
  let tick = 0;
  const types: Record<string, number> = {};
  const queried = new Set<string>();
  const sections = new Set(profile.liveSections);
  return async (emit, alive) => {
    if (sections.has("buttons")) {
      try {
        const b = await client.cmd(CmdId.HUB_GET_BUTTONS);
        if (alive()) emit({ buttons: ParseReply.hubGetButtons(b) });
      } catch { /* ignore */ }
    }
    if (!alive()) return;
    if (sections.has("orientation")) {
      try {
        const o = await client.cmd(CmdId.HUB_GET_ORIENTATION);
        if (alive()) emit({ orientation: ParseReply.hubGetOrientation(o) });
      } catch { /* ignore */ }
    }
    if (sections.has("ports") && tick % 2 === 0) {
      for (const { name, idx } of profile.ports) {
        if (!alive()) return;
        if (!queried.has(name)) {
          try {
            const d = await client.cmd(CmdId.PORT_GET_DEVICE_TYPE, Uint8Array.of(idx));
            types[name] = ParseReply.portGetDeviceType(d);
            if (alive()) emit({ portTypes: { [name]: types[name] } });
          } catch { /* ignore */ }
          queried.add(name);
        }
        if (types[name]) {
          try {
            const d = await client.cmd(CmdId.PORT_GET_VALUE, Uint8Array.of(idx, 0, 0));
            if (alive()) emit({ sensorValues: { [name]: ParseReply.portGetValue(d).filter(isFinite) }, sensorModes: { [name]: 0 } });
          } catch { /* ignore */ }
        }
      }
    }
    if (sections.has("battery") && tick % 20 === 0 && alive()) {
      try {
        const b = ParseReply.hubGetBattery(await client.cmd(CmdId.HUB_GET_BATTERY));
        if (alive()) emit({ battery: { mv: b.mv, pct: b.pct } });
      } catch { /* ignore */ }
    }
    tick++;
  };
}

/** Pause between fallback polling rounds. */
const POLL_INTERVAL_MS = 100;

/** A LIVE STATE frame as a LivePatch (port indexes → the profile's port names). */
export function livePatchFromFrame(f: LiveFrame, portName: (idx: number) => string | undefined): LivePatch {
  const patch: LivePatch = {};
  if (f.buttons) {
    patch.buttons = Object.fromEntries(LIVE_BUTTONS.map((b, i) => [b, !!(f.buttons!.mask & (1 << i))]));
    const presses = LIVE_BUTTONS.filter((_, i) => f.buttons!.edges & (1 << i));
    if (presses.length) patch.buttonPresses = [...presses];
  }
  if (f.orientation) patch.orientation = f.orientation;
  if (f.battery) patch.battery = f.battery;
  if (f.portTypes) {
    patch.portTypes = {};
    for (const [idx, type] of f.portTypes) {
      const name = portName(idx);
      if (name) patch.portTypes[name] = type;
    }
  }
  if (f.portValues) {
    patch.sensorValues = {};
    patch.sensorModes = {};
    for (const v of f.portValues) {
      const name = portName(v.port);
      if (!name) continue;
      patch.sensorValues[name] = v.values;
      patch.sensorModes[name] = v.mode;
    }
  }
  if (f.motion) patch.motion = f.motion;
  return patch;
}

/**
 * Live readings, shared by every subscriber: the hub's LIVE stream (WATCH
 * while anyone listens; protocol 1.7+), else polling.
 */
function liveFacet(client: DeviceClient, profile: BoardProfile): LiveFacet {
  const subs = new Set<(p: LivePatch) => void>();
  const fan = (p: LivePatch) => { for (const s of subs) s(p); };
  const names = new Map<number, string>(profile.ports.map((p) => [p.idx, p.name]));
  const pushed = client.supportsLive;
  let stop: (() => void) | null = null;

  const startPolling = () => {
    let alive = true;
    let timer: ReturnType<typeof setTimeout>;
    const round = livePoller(client, profile);
    const loop = async () => {
      try { await round(fan, () => alive); } catch { /* keep polling */ }
      if (alive) timer = setTimeout(loop, POLL_INTERVAL_MS);
    };
    void loop();
    return () => { alive = false; clearTimeout(timer); };
  };

  const startStream = () => {
    client.setLiveSink((f) => fan(livePatchFromFrame(f, (i) => names.get(i))));
    return () => {
      client.setLiveSink(null);
      void client.liveWatch(false).catch(() => { /* link gone */ });
    };
  };

  return {
    sections: profile.liveSections,
    pushed,
    subscribe(emit) {
      subs.add(emit);
      if (!stop) stop = pushed ? startStream() : startPolling();
      // (Re)WATCH: the hub starts over with a snapshot, which the new subscriber needs.
      if (pushed) void client.liveWatch(true).catch(() => { /* link gone */ });
      return () => {
        if (!subs.delete(emit) || subs.size) return;
        stop?.();
        stop = null;
      };
    },
  };
}

async function openB2opHub(transport: Transport, opts: DriverOpenOptions = {}): Promise<B2opHubHandle> {
  const l = opts.listeners ?? {};
  const client = new DeviceClient(transport, { bleEchoOverUsb: opts.bleEchoOverUsb });
  // Wired before connect(): PROG_START / END and output sent during the
  // handshake (ping / hello / mtu) must not be dropped.
  let closing = false;
  transport.onDisconnect(() => {
    if (closing) return;
    closing = true;
    l.onDisconnect?.();
    // The link is gone (power loss, out of range, unplugged): tear the client
    // down too, or its ping timer, pending waiters and transport listeners
    // outlive the session. With BLE the BluetoothDevice object is shared with
    // later connections to the same hub, so a stale client would keep writing
    // into the new link. The program-end sink goes first: the session already
    // reports the drop.
    client.setProgramEndSink(null);
    void client.disconnect().catch(() => { /* link already closed */ });
  });
  client.setProgramStartSink((i) => l.onProgramStart?.(i));
  client.setProgramEndSink((i) => l.onProgramEnd?.(i));
  client.addStdoutSink((t) => l.onStdout?.(t));
  client.addStderrSink((t) => l.onStderr?.(t));
  client.setEchoSink((f) => l.onEcho?.(f));
  client.setRemoteSink((ev) => l.onRemote?.(ev));
  client.setNetSink((ev) => l.onNet?.(ev));
  await client.connect();

  const identity: DeviceIdentity = {
    friendlyName: client.deviceName,
    chipId: client.chipId,
    transportName: transport.info.name,
    transportId: transport.info.id,
    model: { name: client.boardName, version: client.boardVersion, fw: client.fwVersion },
    protocolVersion: client.protocolVersion,
  };
  // Unknown model names (prototypes) still speak the hub protocol: use the hub
  // layout. Features / pins always come from HELLO (connect() requires them).
  const name = client.boardName;
  const base = profileFor(name, client.boardVersion)
    ?? { ...B2OP_HUB_PROFILE, id: `model:${name}`, modelName: name, label: name || B2OP_HUB_PROFILE.label, match: (n: string) => n === name };
  const caps = client.boardCaps ?? { features: base.features, pins: base.pins };
  const profile = withCaps(base, caps);
  // Simulated devices don't teach the editor about real boards.
  if (transport.kind !== "mock") rememberBoardCaps(name, caps);

  // Hubs with the LIVE stream always have the facet (live-mode programs read
  // it too); older hubs only when there is something to show.
  const live: LiveFacet | undefined = profile.liveSections.length || client.supportsLive
    ? liveFacet(client, profile)
    : undefined;
  const firmware: FirmwareFacet = {
    latestVersion: () => loadFirmwareCatalog().then(
      () => latestB2opFirmware(identity.model.name, identity.model.version, identity.model.fw),
      () => null,
    ),
  };

  return {
    driverId: B2OP_DRIVER_ID,
    transport,
    identity,
    profile,
    client,
    program: {
      runFile: (path) => client.runFile(path),
      stop: () => client.stop(),
      exec: (code) => client.exec(code),
      isRunning: () => client.isProgramRunning(),
    },
    files: {
      ls: (path, o) => client.ls(path, o),
      readFile: (path, o) => client.readFile(path, o),
      readFileRaw: (path, o) => client.readFileRaw(path, o),
      upload: (path, bytes, o) => client.upload(path, bytes, o),
      mv: (src, dst) => client.mv(src, dst),
      cp: (src, dst, o) => client.cp(src, dst, o),
      rm: (path) => client.rm(path),
      mkdir: (path) => client.mkdir(path),
    },
    live,
    liveRun: client.supportsLive
      ? {
          begin: (name) => client.liveSessionBegin(name),
          end: (ok, message) => client.liveSessionEnd(ok, message),
          cmd: (payload) => client.cmdRaw(payload),
          exec: (code) => client.execOrThrow(code),
          eval: (expr) => client.eval(expr),
        }
      : undefined,
    remote: client.supportsRemote
      ? {
          define: (defs) => client.remoteDefine(defs),
          set: (entries, o) => client.remoteSet(entries, o),
          clear: (ids) => client.remoteClear(ids),
        }
      : undefined,
    naming: client.supportsCmd("HUB_SET_NAME")
      ? {
          maxBytes: MAX_DEVICE_NAME_BYTES,
          setName: async (name) => {
            const now = await client.setName(name);
            identity.friendlyName = now;
            return now;
          },
        }
      : undefined,
    firmware,
    echo: client.supportsBleEcho ? { set: (on) => client.setBleEcho(on) } : undefined,
    async disconnect(o) {
      closing = true;
      await client.disconnect(o);
    },
  };
}

export const b2opHubDriver: DeviceDriver = {
  id: B2OP_DRIVER_ID,
  label: "B2OP Hub",
  transports: ["ble", "serial", "mock"],
  bleFilters: ({ name }) => b2opBleFilters(name),
  bleOptionalServices: [NUS_SERVICE],
  // A picked BLE device carries no manufacturer data any more and the name is
  // user-set; USB ids differ per board revision / USB mode. So claim anything
  // other drivers don't (the handshake rejects non-hubs).
  matches: () => true,
  catchAll: true,
  open: openB2opHub,
};
