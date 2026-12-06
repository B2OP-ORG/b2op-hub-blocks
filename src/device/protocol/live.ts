// ── LIVE (kind 0x37, protocol 1.7+) ──────────────────────────────────────────
//
// host → device [op:u8][args]:
//   0x01 WATCH          start this link's state stream (first frames: snapshot)
//   0x00 UNWATCH        stop it (a dropped link stops it too)
//   0x10 SESSION_BEGIN  [name utf8]: live session (the editor runs the program)
//   0x11 SESSION_END    end it
// device → host [0x80 STATE][field…], SEQ 0xFF, each field [id:u8][data]:
//   0x01 BUTTONS     [mask:u8][edges:u8]   bits 0 center 1 up 2 down 3 left 4 right
//   0x02 ORIENT      [pitch, yaw, roll: f32 LE]
//   0x03 BATTERY     [mv:u16 BE][pct:u8][state:u8]
//   0x04 PORT_TYPE   [port:u8][type:u16 BE]       port 0..5 = A..F, 0 = none
//   0x05 PORT_VALUE  [port:u8][mode:u8][n:u8][f32 LE × n]
//   0x06 MOTION      [ax, ay, az mg; gx, gy, gz °/s: f32 LE][calibrated:u8] (live sessions)

export const LIVE_OP = {
  UNWATCH: 0x00,
  WATCH: 0x01,
  SESSION_BEGIN: 0x10,
  SESSION_END: 0x11,
  STATE: 0x80,
} as const;

const LF = {
  BUTTONS: 0x01,
  ORIENT: 0x02,
  BATTERY: 0x03,
  PORT_TYPE: 0x04,
  PORT_VALUE: 0x05,
  MOTION: 0x06,
} as const;

/** Button names by mask bit (bit 0 = center). */
export const LIVE_BUTTONS = ["center", "up", "down", "left", "right"] as const;

/** One decoded STATE frame: only the fields it carried. */
export interface LiveFrame {
  /** Held-button mask and presses since the last report. */
  buttons?: { mask: number; edges: number };
  orientation?: { pitch: number; yaw: number; roll: number };
  /** `state` as hub.battery.state(): 0 unknown, 1 on battery, 2 charging, 3 full. */
  battery?: { mv: number; pct: number; state: number };
  /** Port index → device type (0 = nothing plugged in). */
  portTypes?: Map<number, number>;
  /** Changed mode data, in frame order. */
  portValues?: { port: number; mode: number; values: number[] }[];
  motion?: { accel: [number, number, number]; gyro: [number, number, number]; calibrated: boolean };
}
export type LiveSink = (state: LiveFrame) => void;

/** Decode a device → host LIVE frame; null when it isn't a (well-formed) STATE frame. */
export function decodeLive(payload: Uint8Array): LiveFrame | null {
  if (payload.length < 1 || payload[0] !== LIVE_OP.STATE) return null;
  const dv = new DataView(payload.buffer, payload.byteOffset, payload.byteLength);
  const f32 = (o: number) => dv.getFloat32(o, true);
  const out: LiveFrame = {};
  let i = 1;
  const need = (n: number) => i + n <= payload.length;
  while (i < payload.length) {
    const id = payload[i++];
    switch (id) {
      case LF.BUTTONS:
        if (!need(2)) return null;
        out.buttons = { mask: payload[i], edges: payload[i + 1] | (out.buttons?.edges ?? 0) };
        i += 2;
        break;
      case LF.ORIENT:
        if (!need(12)) return null;
        out.orientation = { pitch: f32(i), yaw: f32(i + 4), roll: f32(i + 8) };
        i += 12;
        break;
      case LF.BATTERY:
        if (!need(4)) return null;
        out.battery = { mv: dv.getUint16(i, false), pct: payload[i + 2], state: payload[i + 3] };
        i += 4;
        break;
      case LF.PORT_TYPE:
        if (!need(3)) return null;
        (out.portTypes ??= new Map()).set(payload[i], dv.getUint16(i + 1, false));
        i += 3;
        break;
      case LF.PORT_VALUE: {
        if (!need(3)) return null;
        const port = payload[i], mode = payload[i + 1], n = payload[i + 2];
        i += 3;
        if (!need(4 * n)) return null;
        const values: number[] = [];
        for (let k = 0; k < n; k++) values.push(f32(i + 4 * k));
        i += 4 * n;
        (out.portValues ??= []).push({ port, mode, values });
        break;
      }
      case LF.MOTION:
        if (!need(25)) return null;
        out.motion = {
          accel: [f32(i), f32(i + 4), f32(i + 8)],
          gyro: [f32(i + 12), f32(i + 16), f32(i + 20)],
          calibrated: payload[i + 24] !== 0,
        };
        i += 25;
        break;
      default:
        // Unknown field: its length is unknown, the rest can't be parsed.
        return out;
    }
  }
  return out;
}

/** Encode a STATE frame payload (mock hub, tests). */
export function encodeLiveState(s: LiveFrame): Uint8Array {
  const out: number[] = [LIVE_OP.STATE];
  const f32 = (v: number) => {
    const b = new Uint8Array(4);
    new DataView(b.buffer).setFloat32(0, v, true);
    out.push(...b);
  };
  if (s.buttons) out.push(LF.BUTTONS, s.buttons.mask & 0xFF, s.buttons.edges & 0xFF);
  if (s.orientation) { out.push(LF.ORIENT); f32(s.orientation.pitch); f32(s.orientation.yaw); f32(s.orientation.roll); }
  if (s.battery) out.push(LF.BATTERY, (s.battery.mv >> 8) & 0xFF, s.battery.mv & 0xFF, s.battery.pct, s.battery.state);
  for (const [port, type] of s.portTypes ?? []) out.push(LF.PORT_TYPE, port, (type >> 8) & 0xFF, type & 0xFF);
  for (const v of s.portValues ?? []) { out.push(LF.PORT_VALUE, v.port, v.mode, v.values.length); v.values.forEach(f32); }
  if (s.motion) { out.push(LF.MOTION); [...s.motion.accel, ...s.motion.gyro].forEach(f32); out.push(s.motion.calibrated ? 1 : 0); }
  return Uint8Array.from(out);
}
