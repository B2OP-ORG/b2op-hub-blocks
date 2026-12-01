// Frame builders for the mock hub (device → host replies).

import { KIND, enc, makeFrame } from "../protocol";

/** Protocol 1.3.0 as sent in HELLO: u32 BE major<<24 | minor<<16 | patch. */
export const MOCK_PROTO_VER = 0x01030000;
const BOARD_NAME = "MockHub";
const BOARD_VERSION = "1.0.0";
const FW_VERSION = "v1.1.0";

export function frameOk(seq: number, payload: Uint8Array = new Uint8Array(0)): Uint8Array {
  return makeFrame(KIND.OK, seq, 0, payload);
}
export function frameErr(seq: number, msg: string): Uint8Array {
  return makeFrame(KIND.ERR, seq, 0, enc.encode(msg));
}
export function frameAck(seq: number, msg = ""): Uint8Array {
  return makeFrame(KIND.ACK, seq, 0, msg ? enc.encode(msg) : new Uint8Array(0));
}
export function frameProgress(seq: number, sent: number, total: number): Uint8Array {
  const p = new Uint8Array(8);
  const v = new DataView(p.buffer);
  v.setUint32(0, sent, false);
  v.setUint32(4, total, false);
  return makeFrame(KIND.PROGRESS, seq, 0, p);
}
export function frameData(seq: number, payload: Uint8Array): Uint8Array {
  return makeFrame(KIND.DATA, seq, 0, payload);
}
export function frameStdout(text: string): Uint8Array {
  return makeFrame(KIND.STDOUT, 0xFF, 0, enc.encode(text));
}
export function frameProgEnd(ok: boolean, msg = ""): Uint8Array {
  const msgBytes = enc.encode(msg);
  const p = new Uint8Array(1 + msgBytes.length);
  p[0] = ok ? 1 : 0;
  p.set(msgBytes, 1);
  return makeFrame(KIND.PROG_END, 0xFF, 0, p);
}
/** Identity the mock hub reports in HELLO. */
export interface MockIdentity {
  /** Friendly device name (1.3+ HELLO field). */
  deviceName: string;
  /** Chip id, 12 hex digits (1.3+ HELLO field). */
  chipId: string;
  /** HELLO proto_ver; below 1.3 the identity fields are left out. */
  protoVer?: number;
}

const DEFAULT_IDENTITY: MockIdentity = { deviceName: "Mock Hub", chipId: "000000000001" };

export function frameHello(id: MockIdentity = DEFAULT_IDENTITY): Uint8Array {
  return makeFrame(KIND.HELLO, 0xFF, 0, helloBoardPayload(id));
}

export function helloBoardPayload(id: MockIdentity = DEFAULT_IDENTITY): Uint8Array {
  const protoVer = id.protoVer ?? MOCK_PROTO_VER;
  const strings = [BOARD_NAME, BOARD_VERSION, FW_VERSION];
  if (((protoVer >>> 16) & 0xFF) >= 3) strings.push(id.deviceName, id.chipId);
  const parts = strings.map((s) => enc.encode(s + "\0"));
  const p = new Uint8Array(4 + parts.reduce((n, b) => n + b.length, 0));
  new DataView(p.buffer).setUint32(0, protoVer, false);
  let off = 4;
  for (const b of parts) { p.set(b, off); off += b.length; }
  return p;
}
