// Files the firmware build puts on the flash file system (generated from the
// firmware repo by `npm run sync-fw-fs`). Boards without an SD card keep one
// project in / next to them: replacing or importing that project leaves them
// alone.

import data from "./firmwareFs.json";

/** Absolute device paths of firmware files ("/lib/mpu6050.mpy", …). */
export const FIRMWARE_FILES: ReadonlySet<string> = new Set(data.files);

/** Folders holding firmware files (at any depth), e.g. "/lib", "/lib/dfrobot". */
export const FIRMWARE_DIRS: ReadonlySet<string> = new Set(
  data.files.flatMap((f) => {
    const parts = f.split("/").slice(1, -1);
    return parts.map((_, i) => "/" + parts.slice(0, i + 1).join("/"));
  }),
);

/** Whether a device file is one of the firmware's own. */
export function isFirmwareFile(path: string): boolean {
  return FIRMWARE_FILES.has(path);
}

/** Whether a device folder holds firmware files (so it must stay, only other contents may go). */
export function holdsFirmwareFiles(dir: string): boolean {
  return FIRMWARE_DIRS.has(dir);
}
