import { dec } from "./framing";
import { RemoteType, type RemoteValue } from "./remote";

// ── NET (kind 0x36, protocol 1.6+) ────────────────────────────────────────────
//
// The device reports every hub.net message its program sends or receives
// (the hubs exchange them over ESP-NOW themselves; the host only observes):
//   [dir:u8][peer_len:u8][peer][name_len:u8][name][type:u8][value]
// dir 0 = sent (peer = target hub, "" = every hub), 1 = received (peer =
// sender). type / value as in REMOTE, plus 4 = None (no value bytes).

/** NET value type None (no value). */
export const NET_TYPE_NONE = 4;

export interface NetEvent {
  received: boolean;
  /** Target hub name (sent; "" = every hub) or sender name (received). */
  peer: string;
  /** Message name. */
  name: string;
  /** Value; null when the message had none. */
  value: RemoteValue | null;
}
export type NetSink = (event: NetEvent) => void;

/** Decode a NET frame; null when malformed. */
export function decodeNet(payload: Uint8Array): NetEvent | null {
  let i = 0;
  const str = (): string | null => {
    if (i >= payload.length || i + 1 + payload[i] > payload.length) return null;
    const s = dec.decode(payload.subarray(i + 1, i + 1 + payload[i]));
    i += 1 + payload[i];
    return s;
  };
  if (payload.length < 1) return null;
  const received = payload[i++] === 1;
  const peer = str();
  const name = str();
  if (peer === null || name === null || i >= payload.length) return null;
  const type = payload[i++];
  const dv = new DataView(payload.buffer, payload.byteOffset, payload.byteLength);
  let value: RemoteValue | null;
  switch (type) {
    case NET_TYPE_NONE: value = null; break;
    case RemoteType.Bool:
      if (i >= payload.length) return null;
      value = payload[i] !== 0;
      break;
    case RemoteType.Int:
    case RemoteType.Float:
      if (i + 4 > payload.length) return null;
      value = type === RemoteType.Int ? dv.getInt32(i, false) : dv.getFloat32(i, true);
      break;
    case RemoteType.Str: {
      const s = str();
      if (s === null) return null;
      value = s;
      break;
    }
    default: return null;
  }
  return { received, peer, name, value };
}

/** A NET value as Python would print it (`None`, `True`, `"go"`, `1.5`). */
export function formatNetValue(v: RemoteValue | null): string {
  if (v === null) return "None";
  if (typeof v === "boolean") return v ? "True" : "False";
  if (typeof v === "string") return JSON.stringify(v);
  return Number.isInteger(v) ? String(v) : String(Math.round(v * 1e6) / 1e6);
}
