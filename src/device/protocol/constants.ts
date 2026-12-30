// The protocol's numbers are generated (ids.ts); here is only what this app chooses itself.

/** Device reply when the link's stream slot / the runner is taken. */
export const ERR_BUSY = "busy";
/** File bytes per UPLOAD DATA chunk (whole frame must fit the device's 2 KiB frame buffer). */
export const UPLOAD_CHUNK = 1024;
/** Max UPLOAD bytes in flight past the device's last PROGRESS (it reports every 4 KiB). */
export const UPLOAD_WINDOW = 4096;
/** DATA frame bytes besides file data: MAGIC + 2-byte LEN varint + SEQ/FLAGS/KIND + offset:u32. */
export const DATA_FRAME_OVERHEAD = 1 + 2 + 3 + 4;
/** Smallest data chunk worth the one-write fast path (below it, use acknowledged 1 KiB chunks). */
export const MIN_FAST_UPLOAD_CHUNK = 64;
