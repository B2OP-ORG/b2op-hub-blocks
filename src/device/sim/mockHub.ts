// In-browser simulated hub: a Transport that speaks the hub protocol (tests + "Mock" connect option).

import type { DataListener, Transport, TransportInfo, Unsubscribe } from "../transport/types";
import {
  KIND, FLAGS_NO_ACK, FLAGS_ECHO, FLAGS_ECHO_RX, FLAGS_EVAL, ERR_BUSY, REMOTE_OP, RemoteType, makeFrame, remoteDefault,
  FrameParser, decodeTwoPaths, enc, dec, encodeRemoteDef, encodeRemoteSet, type RemoteValue,
  LIVE_OP, encodeLiveState, type LiveFrame,
} from "../protocol";
import { frameAck, frameData, frameErr, frameHello, frameOk, frameProgEnd, frameProgStart, frameProgress, frameStdout, helloBoardPayload, MOCK_BOARD_NAMES, MOCK_PROTO_VER, type MockBoard, type MockIdentity } from "./mockFrames";
import { CmdId } from "../cmdHelpers";

const MOCK_MTU = 185;
const PROGRESS_EVERY = 4096;
const READ_CHUNK = 512;

export interface MockOptions {
  stdout?: string;
  files?: Record<string, Uint8Array>;
  /** Friendly name reported in HELLO (default "Mock Hub"). */
  name?: string;
  /** Chip id reported in HELLO and used as the transport id (default "000000000001"). */
  chipId?: string;
  /** HELLO proto_ver (default 1.7.0). */
  protoVer?: number;
  /** Simulated board (default the B2OP hub). */
  board?: MockBoard;
}

/** Longest name HUB_SET_NAME accepts (like the firmware). */
const MAX_NAME_BYTES = 29;

// ── MockTransport ─────────────────────────────────────────────────────────────

export class MockTransport implements Transport {
  readonly kind = "mock" as const;
  readonly info: TransportInfo;
  private _connected = false;
  private dataCbs = new Set<DataListener>();
  private discCbs = new Set<() => void>();
  private parser = new FrameParser((seq, flags, kind, payload) => this.dispatch(seq, flags, kind, payload));
  public files: Record<string, Uint8Array>;
  /** Explicitly created (possibly empty) directories, without trailing slash. */
  public dirs = new Set<string>();
  private _nextStdout: string;
  /** Active UPLOAD: DATA chunks [offset][bytes] fill `buf`; `done` = contiguous bytes written. */
  private pendingUpload: { seq: number; path: string; buf: Uint8Array; done: number; lastReport: number } | null = null;
  /** Active READ streams by SEQ (ABORT stops them). */
  private activeReads = new Set<number>();
  /** Test hook: when true, READ chunks are only sent when `pumpRead()` is called. */
  public manualRead = false;
  private readQueue: (() => void)[] = [];
  /** ECHO_BLE state (the mock behaves like a USB link). */
  public bleEcho = false;
  /**
   * REMOTE slots, one id space like the firmware (Hub::Remote): host
   * controls (`owner: "host"`) and program messages (`owner: "program"`).
   */
  public remoteControls = new Map<number, { type: RemoteType; name: string; value: RemoteValue; owner: "host" | "program" }>();
  /** SEQ of the last applied REMOTE SET (stale SETs are skipped, like the firmware). */
  private remoteSeq: number | null = null;

  /** Identity sent in HELLO; HUB_SET_NAME changes `deviceName`. */
  public identity: MockIdentity;
  /** Clock set by the last HELLO_REQ (`local_time_ms`, ≥ 1.5), or null. */
  public hostTimeMs: number | null = null;
  /** LIVE WATCH state (≥ 1.7). */
  public liveWatching = false;
  /** Name of the running live session (≥ 1.7), or null. */
  public liveSession: string | null = null;
  /** How the last live session ended (SESSION_END [ok][message], or a STOP). */
  public liveSessionEnd: { ok: boolean; message: string } | null = null;
  /** GPIO levels (GPIO_WRITE sets, GPIO_READ reads; tests may set inputs). */
  public gpioLevels: Record<number, number> = {};
  /** Every CMD payload received ([CmdId][args…]). */
  public cmdLog: Uint8Array[] = [];
  /** Every plain EXEC source received. */
  public execLog: string[] = [];
  /** Every EXEC EVAL expression received. */
  public evalLog: string[] = [];
  /** Answers EXEC EVAL with a repr (throw → ERR with the message). Default "None". */
  public evalHandler: (expr: string) => string = () => "None";
  /** What a WATCH snapshot reports (tests may change it). */
  public liveSnapshot: LiveFrame = {
    buttons: { mask: 0, edges: 0 },
    orientation: { pitch: 0, yaw: 0, roll: 0 },
    battery: { mv: 8000, pct: 80, state: 1 },
    portTypes: new Map([[0, 0], [1, 0], [2, 0], [3, 0], [4, 0], [5, 0]]),
  };

  constructor(opts: MockOptions = {}) {
    this.files = { ...(opts.files ?? {}) };
    this._nextStdout = opts.stdout ?? "";
    this.identity = { deviceName: opts.name ?? "Mock Hub", chipId: opts.chipId ?? "000000000001", protoVer: opts.protoVer, board: opts.board };
    this.info = { name: "MockDevice", mtu: MOCK_MTU, id: `mock:${this.identity.chipId}` };
  }

  get connected(): boolean { return this._connected; }

  async connect(): Promise<void> {
    this._connected = true;
    queueMicrotask(() => this.emit(frameHello(this.identity)));
  }

  async disconnect(): Promise<void> {
    this._connected = false;
    for (const cb of this.discCbs) cb();
  }

  onData(cb: DataListener): Unsubscribe {
    this.dataCbs.add(cb);
    return () => this.dataCbs.delete(cb);
  }

  onDisconnect(cb: () => void): Unsubscribe {
    this.discCbs.add(cb);
    return () => this.discCbs.delete(cb);
  }

  setNextStdout(s: string): void { this._nextStdout = s; }

  writeFast(chunk: Uint8Array): Promise<void> { return this.write(chunk); }

  async write(chunk: Uint8Array): Promise<void> {
    if (!this._connected) throw new Error("Not connected");
    this.parser.feed(chunk);
  }

  /** Send queued READ chunks (only used with `manualRead`). Returns how many were sent. */
  pumpRead(n = Infinity): number {
    let sent = 0;
    while (sent < n && this.readQueue.length) { this.readQueue.shift()!(); sent++; }
    return sent;
  }

  private uploadChunk(seq: number, payload: Uint8Array): void {
    const up = this.pendingUpload;
    if (!up || up.seq !== seq) { this.reply(frameErr(seq, "DATA: no active upload")); return; }
    if (payload.length < 4) { this.pendingUpload = null; this.reply(frameErr(seq, "UPLOAD: bad chunk")); return; }
    const off = new DataView(payload.buffer, payload.byteOffset, 4).getUint32(0, false);
    const data = payload.subarray(4);
    if (off !== up.done) return; // mock: in-order only; duplicates ignored
    up.buf.set(data.subarray(0, up.buf.length - off), off);
    up.done = Math.min(up.buf.length, off + data.length);
    const total = up.buf.length;
    if (up.done === total) {
      this.pendingUpload = null;
      this.files[up.path] = up.buf;
      this.reply(frameProgress(seq, total, total));
      this.reply(frameOk(seq));
    } else if (up.done - up.lastReport >= PROGRESS_EVERY) {
      up.lastReport = up.done;
      this.reply(frameProgress(seq, up.done, total));
    }
  }

  private startRead(seq: number, bytes: Uint8Array): void {
    this.activeReads.add(seq);
    const size = new Uint8Array(4);
    new DataView(size.buffer).setUint32(0, bytes.length, false);
    this.reply(makeFrame(KIND.ACK, seq, 0, size));
    const steps: (() => void)[] = [];
    for (let off = 0; off < bytes.length; off += READ_CHUNK) {
      steps.push(() => {
        if (!this.activeReads.has(seq)) return;
        const data = bytes.subarray(off, off + READ_CHUNK);
        const p = new Uint8Array(4 + data.length);
        new DataView(p.buffer).setUint32(0, off, false);
        p.set(data, 4);
        this.emit(frameData(seq, p));
      });
    }
    steps.push(() => {
      if (!this.activeReads.delete(seq)) return;
      this.emit(frameOk(seq));
    });
    if (this.manualRead) this.readQueue.push(...steps);
    else for (const st of steps) queueMicrotask(st);
  }

  private emit(frame: Uint8Array): void {
    for (const cb of this.dataCbs) cb(frame);
  }

  /** Test hook: deliver a BLE frame copy (FLAGS ECHO, + ECHO_RX for host→hub) if echo is on. */
  emitBleEcho(kind: number, seq: number, payload: Uint8Array, rx: boolean): void {
    if (!this.bleEcho) return;
    this.emit(makeFrame(kind, seq, FLAGS_ECHO | (rx ? FLAGS_ECHO_RX : 0), payload));
  }

  /** One stream (UPLOAD / READ) per link, like the firmware. */
  private get streaming(): boolean {
    return this.pendingUpload !== null || this.activeReads.size > 0;
  }

  private reply(frame: Uint8Array): void {
    queueMicrotask(() => this.emit(frame));
  }

  /** Test hook: send an unsolicited REMOTE frame (program message) to the host. */
  emitRemote(payload: Uint8Array): void {
    this.emit(makeFrame(KIND.REMOTE, 0xFF, 0, payload));
  }

  /** Test hook: push a LIVE STATE frame, like the hub does while the host WATCHes. */
  emitLive(frame: LiveFrame): void {
    if (this.liveWatching) this.emit(makeFrame(KIND.LIVE, 0xFF, 0, encodeLiveState(frame)));
  }

  /** LIVE ops; null = OK, else the ERR text. */
  private handleLive(p: Uint8Array): string | null {
    if (((this.identity.protoVer ?? MOCK_PROTO_VER) >>> 16) % 256 < 7) return "unknown kind: 0x37";
    if (p.length === 0) return "LIVE: empty";
    switch (p[0]) {
      case LIVE_OP.WATCH:
        this.liveWatching = true;
        // Snapshot after the OK, like the firmware's next stream round.
        queueMicrotask(() => queueMicrotask(() => this.emitLive(this.liveSnapshot)));
        return null;
      case LIVE_OP.UNWATCH:
        this.liveWatching = false;
        return null;
      case LIVE_OP.SESSION_BEGIN: {
        if (this.liveSession !== null) return "busy";
        const name = dec.decode(p.subarray(1));
        if (!name) return "LIVE: bad name";
        this.liveSession = name;
        this.liveSessionEnd = null;
        queueMicrotask(() => queueMicrotask(() => this.emit(frameProgStart(name))));
        return null;
      }
      case LIVE_OP.SESSION_END: {
        if (this.liveSession === null) return "LIVE: no session";
        const ok = p.length < 2 || p[1] !== 0;
        this.endLiveSession(ok, dec.decode(p.subarray(2)));
        return null;
      }
      default:
        return "LIVE: bad op";
    }
  }

  /** End the live session like the firmware: PROG_END [ok][name] after the reply. */
  private endLiveSession(ok: boolean, message: string): void {
    const name = this.liveSession ?? "";
    this.liveSession = null;
    this.liveSessionEnd = { ok, message };
    queueMicrotask(() => queueMicrotask(() => this.emit(frameProgEnd(ok, name))));
  }

  /** Test hook: send an unsolicited NET frame (a hub.net message the program sent / received). */
  emitNet(payload: Uint8Array): void {
    this.emit(makeFrame(KIND.NET, 0xFF, 0, payload));
  }

  /** Program slots dropped (host DEFINE / same-name create) → unsolicited CLEAR with their ids. */
  private emitRemoteGone(ids: number[]): void {
    if (ids.length) this.emitRemote(Uint8Array.of(REMOTE_OP.CLEAR, ...ids));
  }

  /** Create / replace slot `id`, dropping another slot with the same name; returns dropped program ids. */
  private defineRemoteSlot(id: number, type: RemoteType, name: string, owner: "host" | "program"): number[] {
    const gone: number[] = [];
    for (const [other, slot] of this.remoteControls) {
      if (slot.name === name && other !== id) {
        if (slot.owner === "program") gone.push(other);
        this.remoteControls.delete(other);
      }
    }
    const prev = this.remoteControls.get(id);
    if (prev?.owner === "program" && owner === "host") gone.push(id);
    this.remoteControls.set(id, { type, name, value: remoteDefault(type), owner });
    return gone;
  }

  /** Test hook: `remote.create_message(id, name, type)` (mirrors Hub::Remote::createMessage); returns an error or null. */
  programCreate(id: number, name: string, type: RemoteType): string | null {
    const cur = this.remoteControls.get(id);
    if (cur?.owner === "host") return cur.name === name && cur.type === type ? null : "id taken";
    for (const [other, slot] of this.remoteControls) {
      if (other !== id && slot.owner === "host" && slot.name === name) return "name taken";
    }
    this.emitRemoteGone(this.defineRemoteSlot(id, type, name, "program"));
    this.emitRemote(Uint8Array.of(REMOTE_OP.DEFINE, ...encodeRemoteDef({ id, type, name })));
    return null;
  }

  /** Test hook: `remote.send(id, value)` on any slot (mirrors Hub::Remote::programSet); returns an error or null. */
  programSend(id: number, value: RemoteValue): string | null {
    const slot = this.remoteControls.get(id);
    if (!slot) return "no slot";
    slot.value = value;
    this.emitRemote(Uint8Array.of(REMOTE_OP.SET, ...encodeRemoteSet({ id, type: slot.type, value })));
    return null;
  }

  /** Test hook: program end (Hub::Remote::clearMessages). */
  programEnd(): void {
    let any = false;
    for (const [id, slot] of this.remoteControls) {
      if (slot.owner === "program") { this.remoteControls.delete(id); any = true; }
    }
    if (any) this.emitRemote(Uint8Array.of(REMOTE_OP.CLEAR));
  }

  /** REMOTE handling (mirrors Protocol.cpp handleRemote); returns an error or null. */
  private handleRemote(seq: number, p: Uint8Array): string | null {
    if (p.length === 0) return "REMOTE: empty";
    const dv = new DataView(p.buffer, p.byteOffset, p.byteLength);
    let i = 1;
    switch (p[0]) {
      case REMOTE_OP.DEFINE:
        this.remoteSeq = null;
        while (i < p.length) {
          if (p.length - i < 3) return "REMOTE: short";
          const [id, type, nlen] = [p[i], p[i + 1], p[i + 2]];
          i += 3;
          if (type > RemoteType.Str) return "REMOTE: bad type";
          if (p.length - i < nlen) return "REMOTE: short";
          if (nlen < 1 || nlen > 32) return "REMOTE: bad name";
          const name = dec.decode(p.subarray(i, i + nlen));
          i += nlen;
          this.emitRemoteGone(this.defineRemoteSlot(id, type as RemoteType, name, "host"));
        }
        return null;
      case REMOTE_OP.SET:
        if (this.remoteSeq !== null && ((((seq - this.remoteSeq) & 0xFF) << 24) >> 24) <= 0) return null; // stale
        this.remoteSeq = seq;
        while (i < p.length) {
          const id = p[i++];
          const slot = this.remoteControls.get(id);
          if (!slot) return `REMOTE: unknown id ${id}`;
          const need = slot.type === RemoteType.Bool ? 1 : slot.type === RemoteType.Str ? 1 + (p[i] ?? 0) : 4;
          if (p.length - i < need) return "REMOTE: short";
          slot.value = slot.type === RemoteType.Int ? dv.getInt32(i, false)
            : slot.type === RemoteType.Float ? dv.getFloat32(i, true)
            : slot.type === RemoteType.Bool ? p[i] !== 0
            : dec.decode(p.subarray(i + 1, i + need));
          i += need;
        }
        return null;
      case REMOTE_OP.CLEAR:
        this.remoteSeq = null;
        // Host CLEAR only removes host slots (program messages stay).
        if (p.length === 1) {
          for (const [id, slot] of this.remoteControls) if (slot.owner === "host") this.remoteControls.delete(id);
        }
        for (; i < p.length; i++) if (this.remoteControls.get(p[i])?.owner === "host") this.remoteControls.delete(p[i]);
        return null;
      default:
        return "REMOTE: bad op";
    }
  }

  /** KIND_CMD: hub diagnostics with fixed values, HUB_SET_NAME, port commands accepted as no-ops. */
  private handleCmd(seq: number, p: Uint8Array): Uint8Array {
    if (p.length === 0) return frameErr(seq, "CMD: empty");
    this.cmdLog.push(p.slice());
    switch (p[0]) {
      case CmdId.HUB_GET_BATTERY: return frameData(seq, Uint8Array.of(0x1F, 0x40, 80)); // 8000 mV, 80 %
      case CmdId.HUB_GET_BUTTONS: return frameData(seq, Uint8Array.of(0));
      case CmdId.HUB_GET_ORIENTATION: return frameData(seq, new Uint8Array(12));
      case CmdId.HUB_SET_NAME: {
        if (((this.identity.protoVer ?? MOCK_PROTO_VER) >>> 16) % 256 < 3) return frameErr(seq, "CMD: unknown");
        const name = dec.decode(p.subarray(1)).trim();
        if (enc.encode(name).length > MAX_NAME_BYTES || [...name].some((c) => c.charCodeAt(0) < 0x20 || c.charCodeAt(0) === 0x7F)) return frameErr(seq, "CMD: invalid name");
        this.identity = { ...this.identity, deviceName: name || `${MOCK_BOARD_NAMES[this.identity.board ?? "hub"]} ${this.identity.chipId.slice(-4)}` };
        return frameData(seq, enc.encode(this.identity.deviceName));
      }
      case CmdId.GPIO_WRITE:
      case CmdId.NEOPIXEL_WRITE:
        if (((this.identity.protoVer ?? MOCK_PROTO_VER) >>> 16) % 256 < 7) return frameErr(seq, "CMD: unknown");
        if (p[0] === CmdId.GPIO_WRITE) this.gpioLevels[p[1]] = p[2] ? 1 : 0;
        return frameOk(seq);
      case CmdId.GPIO_READ:
        if (((this.identity.protoVer ?? MOCK_PROTO_VER) >>> 16) % 256 < 7) return frameErr(seq, "CMD: unknown");
        return frameData(seq, Uint8Array.of(this.gpioLevels[p[1]] ?? 0));
      case CmdId.PORT_GET_DEVICE_TYPE: return frameData(seq, Uint8Array.of(0, 0));
      case CmdId.PORT_GET_VALUE: return frameData(seq, new Uint8Array(4));
      default:
        return p[0] >= 0x20 ? frameErr(seq, "CMD: unknown") : frameOk(seq);
    }
  }

  private dispatch(seq: number, flags: number, kind: number, payload: Uint8Array): void {
    // NO_ACK: process but don't respond (we still handle the command)
    const noAck = !!(flags & FLAGS_NO_ACK);

    switch (kind) {
      case KIND.HELLO_REQ: {
        this.remoteSeq = null; // new host, new SEQ counter
        if (payload.length >= 8) {
          this.hostTimeMs = Number(new DataView(payload.buffer, payload.byteOffset, 8).getBigUint64(0, false));
        }
        if (!noAck) this.reply(frameOk(seq, helloBoardPayload(this.identity)));
        break;
      }
      case KIND.PING: {
        if (!noAck) this.reply(frameOk(seq));
        break;
      }
      case KIND.MTU_REQ: {
        if (!noAck) {
          const p = new Uint8Array(2);
          new DataView(p.buffer).setUint16(0, MOCK_MTU, false);
          this.reply(frameOk(seq, p));
        }
        break;
      }
      case KIND.STOP: {
        if (!noAck) this.reply(frameOk(seq));
        if (this.liveSession !== null) this.endLiveSession(true, "");
        break;
      }
      case KIND.EXEC: {
        const src = dec.decode(payload);
        let reply: Uint8Array;
        if (flags & FLAGS_EVAL) {
          this.evalLog.push(src);
          try { reply = frameOk(seq, enc.encode(this.evalHandler(src))); } catch (e) { reply = frameErr(seq, (e as Error).message); }
        } else {
          this.execLog.push(src);
          reply = frameOk(seq);
        }
        if (!noAck) this.reply(reply);
        break;
      }
      case KIND.RUN: {
        const path = dec.decode(payload);
        if (!this.files[path]) {
          if (!noAck) this.reply(frameErr(seq, `no such file: ${path}`));
          break;
        }
        if (!noAck) this.reply(frameOk(seq));
        const stdout = this._nextStdout;
        this._nextStdout = "";
        queueMicrotask(() => {
          if (stdout) this.emit(frameStdout(stdout));
          this.emit(frameProgEnd(true));
        });
        break;
      }
      case KIND.UPLOAD: {
        // [path_len:u8][path][file_size:u32 BE] → ACK, then DATA [offset][bytes] chunks → PROGRESS* → OK
        if (payload.length < 1) { this.reply(frameErr(seq, "UPLOAD: empty payload")); break; }
        const pathLen = payload[0];
        if (1 + pathLen + 4 > payload.length) { this.reply(frameErr(seq, "UPLOAD: bad header")); break; }
        const path = dec.decode(payload.subarray(1, 1 + pathLen));
        const size = new DataView(payload.buffer, payload.byteOffset + 1 + pathLen, 4).getUint32(0, false);
        if (this.streaming) { this.reply(frameErr(seq, ERR_BUSY)); break; }
        this.reply(frameAck(seq));
        if (size === 0) {
          this.files[path] = new Uint8Array(0);
          this.reply(frameOk(seq));
        } else {
          this.pendingUpload = { seq, path, buf: new Uint8Array(size), done: 0, lastReport: 0 };
        }
        break;
      }
      case KIND.DATA: {
        this.uploadChunk(seq, payload);
        break;
      }
      case KIND.READ: {
        const path = dec.decode(payload);
        const bytes = this.files[path];
        if (!bytes) { this.reply(frameErr(seq, `read: no such file: ${path}`)); break; }
        if (this.streaming) { this.reply(frameErr(seq, ERR_BUSY)); break; }
        this.startRead(seq, bytes);
        break;
      }
      case KIND.ABORT: {
        const target = payload.length ? payload[0] : null;
        let hit = false;
        if (this.pendingUpload && (target === null || this.pendingUpload.seq === target)) {
          this.reply(frameErr(this.pendingUpload.seq, "aborted"));
          this.pendingUpload = null;
          hit = true;
        }
        for (const r of [...this.activeReads]) {
          if (target !== null && r !== target) continue;
          this.activeReads.delete(r);
          this.reply(frameErr(r, "aborted"));
          hit = true;
        }
        if (target !== null && !hit) this.reply(frameErr(seq, "ABORT: no such stream"));
        else this.reply(frameOk(seq));
        break;
      }
      case KIND.LS: {
        // 1.8+: path NUL [start:u16 BE] asks for one page.
        const paged = payload.length >= 3 && payload[payload.length - 3] === 0;
        const start = paged ? (payload[payload.length - 2] << 8) | payload[payload.length - 1] : 0;
        const path = dec.decode(paged ? payload.subarray(0, payload.length - 3) : payload);
        // Gather entries from files map whose keys start with path/
        const prefix = path.endsWith("/") ? path : path + "/";
        const seen = new Set<string>();
        const entries: { name: string; isDir: boolean }[] = [];
        for (const key of Object.keys(this.files)) {
          if (!key.startsWith(prefix)) continue;
          const rel = key.slice(prefix.length);
          const sep = rel.indexOf("/");
          if (sep === -1) {
            if (!seen.has(rel)) { seen.add(rel); entries.push({ name: rel, isDir: false }); }
          } else {
            const dir = rel.slice(0, sep);
            if (!seen.has(dir)) { seen.add(dir); entries.push({ name: dir, isDir: true }); }
          }
        }
        for (const d of this.dirs) {
          if (!d.startsWith(prefix)) continue;
          const name = d.slice(prefix.length).split("/")[0];
          if (name && !seen.has(name)) { seen.add(name); entries.push({ name, isDir: true }); }
        }
        // Pack [is_dir:u8][name\0]...
        const parts: Uint8Array[] = entries.map(e => {
          const nb = enc.encode(e.name + "\0");
          const r = new Uint8Array(1 + nb.length);
          r[0] = e.isDir ? 1 : 0;
          r.set(nb, 1);
          return r;
        });
        // Like the firmware: at most this many bytes in one reply.
        const packed = new Uint8Array(paged ? 1024 : 2048);
        let off = paged ? 1 : 0;
        for (const p of parts.slice(start)) {
          if (off + p.length > packed.length) { if (paged) packed[0] = 1; break; }
          packed.set(p, off);
          off += p.length;
        }
        if (!noAck) this.reply(frameData(seq, packed.slice(0, off)));
        break;
      }
      case KIND.MV: {
        const result = decodeTwoPaths(payload);
        if (!result) { if (!noAck) this.reply(frameErr(seq, "MV: bad payload")); break; }
        const [src, dst] = result;
        if (!this.files[src]) { if (!noAck) this.reply(frameErr(seq, `no such file: ${src}`)); break; }
        this.files[dst] = this.files[src];
        delete this.files[src];
        if (!noAck) this.reply(frameOk(seq));
        break;
      }
      case KIND.CP: {
        const result = decodeTwoPaths(payload);
        if (!result) { if (!noAck) this.reply(frameErr(seq, "CP: bad payload")); break; }
        const [src, dst] = result;
        if (!this.files[src]) { if (!noAck) this.reply(frameErr(seq, `no such file: ${src}`)); break; }
        if (this.streaming) { this.reply(frameErr(seq, ERR_BUSY)); break; }
        this.reply(frameAck(seq));
        this.files[dst] = this.files[src].slice();
        this.reply(frameOk(seq));
        break;
      }
      case KIND.RM: {
        const path = dec.decode(payload);
        if (this.dirs.has(path) && !this.files[path]) {
          // Like littlefs: an empty folder can be removed, a full one can't.
          const prefix = path + "/";
          if (Object.keys(this.files).some((k) => k.startsWith(prefix)) || [...this.dirs].some((d) => d.startsWith(prefix))) {
            if (!noAck) this.reply(frameErr(seq, `rm: ${path}`));
            break;
          }
          this.dirs.delete(path);
          if (!noAck) this.reply(frameOk(seq));
          break;
        }
        if (!this.files[path]) { if (!noAck) this.reply(frameErr(seq, `no such file: ${path}`)); break; }
        delete this.files[path];
        if (!noAck) this.reply(frameOk(seq));
        break;
      }
      case KIND.ECHO_BLE: {
        if (payload.length) this.bleEcho = payload[0] !== 0;
        if (!noAck) this.reply(frameOk(seq, Uint8Array.of(this.bleEcho ? 1 : 0)));
        break;
      }
      case KIND.MKDIR: {
        const path = dec.decode(payload).replace(/\/+$/, "");
        if (!path.startsWith("/")) { if (!noAck) this.reply(frameErr(seq, "MKDIR: relative path")); break; }
        if (this.files[path]) { if (!noAck) this.reply(frameErr(seq, `not a directory: ${path}`)); break; }
        let cur = "";
        for (const seg of path.split("/").filter(Boolean)) {
          cur += "/" + seg;
          this.dirs.add(cur);
        }
        if (!noAck) this.reply(frameOk(seq));
        break;
      }
      case KIND.REMOTE: {
        const err = this.handleRemote(seq, payload);
        if (!noAck) this.reply(err ? frameErr(seq, err) : frameOk(seq));
        break;
      }
      case KIND.CMD: {
        const reply = this.handleCmd(seq, payload);
        if (!noAck) this.reply(reply);
        break;
      }
      case KIND.LIVE: {
        const err = this.handleLive(payload);
        if (!noAck) this.reply(err ? frameErr(seq, err) : frameOk(seq));
        break;
      }
      default:
        if (!noAck) this.reply(frameErr(seq, `unknown kind: 0x${kind.toString(16)}`));
    }
  }
}
