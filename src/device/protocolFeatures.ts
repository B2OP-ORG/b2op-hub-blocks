import type { KIND } from "./protocol/constants";
import type { CmdId } from "./cmdHelpers";

/**
 * Per-minor-version feature table for protocol major 1.
 *
 * Each entry lists every message type (KIND), CMD subtype (CmdId) and
 * capability flag with a boolean saying whether a device speaking that minor
 * version supports it. The Record types force every KIND / CmdId / flag to
 * appear, so adding a new one fails to compile until each minor's table says
 * whether it has it.
 */

export type KindName = keyof typeof KIND;
export type CmdName = keyof typeof CmdId;

/**
 * Device capabilities that change how the host may use existing messages
 * (no new KIND / CmdId). Not to be confused with the frame FLAGS byte.
 *   FAST_UPLOAD  UPLOAD DATA may go as one BLE write-without-response per
 *                frame: 8 KiB BLE RX ring, 32-chunk reorder window (1.1).
 *   EXEC_EVAL    EXEC honours FLAGS EVAL (repr of one expression in OK) and
 *                works inside a live session (1.7).
 *   PAGED_LS     LS takes a start index and says whether more entries follow;
 *                without it the hub cuts a listing at 2 KiB (1.8).
 */
export type FlagName = "FAST_UPLOAD" | "EXEC_EVAL" | "PAGED_LS";

export interface ProtoFeatures {
  kinds: Record<KindName, boolean>;
  cmds: Record<CmdName, boolean>;
  flags: Record<FlagName, boolean>;
}

const PROTO_1_0: ProtoFeatures = {
  kinds: {
    HELLO_REQ:  true,
    PING:       true,
    MTU_REQ:    true,
    RUN:        true,
    STOP:       true,
    UPLOAD:     true,
    READ:       true,
    LS:         true,
    MV:         true,
    CP:         true,
    RM:         true,
    MKDIR:      true,
    ABORT:      true,
    ECHO_BLE:   true,
    REMOTE:     false,
    TRASH:      false,
    HELLO:      true,
    OK:         true,
    ERR:        true,
    ACK:        true,
    PROGRESS:   true,
    DATA:       true,
    STDOUT:     true,
    STDERR:     true,
    PROG_END:   true,
    PROG_START: true,
    EXEC:       true,
    CMD:        true,
    NET:        false,
    LIVE:       false,
  },
  cmds: {
    MOTOR_START_POWER:      true,
    MOTOR_START_SPEED:      true,
    MOTOR_START_SPEED_TIME: true,
    MOTOR_START_SPEED_DEG:  true,
    MOTOR_GOTO_ABS_POS:     true,
    MOTOR_PRESET_ENCODER:   true,
    MOTOR_SET_ACC_TIME:     true,
    MOTOR_SET_DEC_TIME:     true,
    PORT_SET_RGB:           true,
    PORT_SET_RGB_IDX:       true,
    PORT_SET_MODE:          true,
    PORT_WRITE_DATA:        true,
    PORT_GET_VALUE:         true,
    PORT_GET_DEVICE_TYPE:   true,
    PORT_FORCE_DEVICE_TYPE: true,
    HUB_GET_BATTERY:        true,
    HUB_GET_BUTTONS:        true,
    HUB_GET_ORIENTATION:    true,
    HUB_SET_NAME:           false,
    GPIO_WRITE:             false,
    GPIO_READ:              false,
    NEOPIXEL_WRITE:         false,
  },
  flags: {
    FAST_UPLOAD: false,
    EXEC_EVAL:   false,
    PAGED_LS:    false,
  },
};

const PROTO_1_1: ProtoFeatures = {
  kinds: { ...PROTO_1_0.kinds },
  cmds:  { ...PROTO_1_0.cmds },
  flags: {
    ...PROTO_1_0.flags,
    FAST_UPLOAD: true,
  },
};

/**
 * 1.2: REMOTE kind (controls for the `remote` module + program messages, one
 * id space; the program may also set controls).
 * The device also honours FLAGS NO_ACK from 1.2 on (older firmware replied
 * anyway); the host never waits for NO_ACK replies, so that needs no flag.
 */
const PROTO_1_2: ProtoFeatures = {
  kinds: { ...PROTO_1_1.kinds, REMOTE: true },
  cmds:  { ...PROTO_1_1.cmds },
  flags: { ...PROTO_1_1.flags },
};

/**
 * 1.3: device identity. HELLO adds the friendly device name and the chip id
 * (base MAC); CMD HUB_SET_NAME renames the hub (stored on the hub, used as its
 * BLE name). The BLE advert carries manufacturer data for the chooser filter.
 */
const PROTO_1_3: ProtoFeatures = {
  kinds: { ...PROTO_1_2.kinds },
  cmds:  { ...PROTO_1_2.cmds, HUB_SET_NAME: true },
  flags: { ...PROTO_1_2.flags },
};

/**
 * 1.4: board capabilities. HELLO adds the board features (from Board.h HAS_*)
 * and the user pin table; no new kinds or CMDs. The app needs 1.4 or newer
 * (MIN_PROTO_MINOR): older devices are refused at connect.
 */
const PROTO_1_4: ProtoFeatures = {
  kinds: { ...PROTO_1_3.kinds },
  cmds:  { ...PROTO_1_3.cmds },
  flags: { ...PROTO_1_3.flags },
};

/**
 * 1.5: host time. HELLO_REQ carries the host's local wall-clock time and the
 * hub sets its clock from it (older hubs ignore the payload, so it is always
 * sent); no new kinds or CMDs.
 */
const PROTO_1_5: ProtoFeatures = {
  kinds: { ...PROTO_1_4.kinds },
  cmds:  { ...PROTO_1_4.cmds },
  flags: { ...PROTO_1_4.flags },
};

/**
 * 1.6: hub-to-hub messages. HELLO features gain `net` (the hub.net module,
 * ESP-NOW between hubs); the unsolicited NET kind reports every message the
 * program sends / receives.
 */
const PROTO_1_6: ProtoFeatures = {
  kinds: { ...PROTO_1_5.kinds, NET: true },
  cmds:  { ...PROTO_1_5.cmds },
  flags: { ...PROTO_1_5.flags },
};

/**
 * 1.7: live data and live mode. LIVE kind (WATCH stream of changed hub state,
 * live sessions where the editor runs the program), EXEC EVAL, GPIO / NeoPixel
 * CMDs. HELLO features gain `live`.
 */
const PROTO_1_7: ProtoFeatures = {
  kinds: { ...PROTO_1_6.kinds, LIVE: true },
  cmds:  { ...PROTO_1_6.cmds, GPIO_WRITE: true, GPIO_READ: true, NEOPIXEL_WRITE: true },
  flags: { ...PROTO_1_6.flags, EXEC_EVAL: true },
};

/**
 * 1.8: complete listings of big folders. LS takes [path NUL start:u16] and
 * then answers [more:u8][entries].
 */
const PROTO_1_8: ProtoFeatures = {
  kinds: { ...PROTO_1_7.kinds },
  cmds:  { ...PROTO_1_7.cmds },
  flags: { ...PROTO_1_7.flags, PAGED_LS: true },
};

/**
 * 1.9: a trash on the hub. TRASH kind: move to the trash, list, restore, delete
 * and empty. RM still deletes for good.
 */
const PROTO_1_9: ProtoFeatures = {
  kinds: { ...PROTO_1_8.kinds, TRASH: true },
  cmds:  { ...PROTO_1_8.cmds },
  flags: { ...PROTO_1_8.flags },
};

/** Index = minor version. */
export const PROTO_FEATURES: readonly ProtoFeatures[] = [
  PROTO_1_0,
  PROTO_1_1,
  PROTO_1_2,
  PROTO_1_3,
  PROTO_1_4,
  PROTO_1_5,
  PROTO_1_6,
  PROTO_1_7,
  PROTO_1_8,
  PROTO_1_9,
];

/**
 * Feature set for a device's HELLO proto_ver. A minor newer than this app
 * knows maps to the newest known table (minors are backwards compatible).
 */
export function protoFeatures(protoVer: number): ProtoFeatures {
  const minor = (protoVer >>> 16) & 0xFF; // proto_ver = major<<24 | minor<<16 | patch
  return PROTO_FEATURES[Math.min(minor, PROTO_FEATURES.length - 1)];
}

export function supportsKind(protoVer: number, kind: KindName): boolean {
  return protoFeatures(protoVer).kinds[kind];
}

export function supportsCmd(protoVer: number, cmd: CmdName): boolean {
  return protoFeatures(protoVer).cmds[cmd];
}

export function supportsFlag(protoVer: number, flag: FlagName): boolean {
  return protoFeatures(protoVer).flags[flag];
}
