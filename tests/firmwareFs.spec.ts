import { describe, expect, it } from "vitest";
import { FIRMWARE_DIRS, holdsFirmwareFiles, isFirmwareFile } from "../src/device/firmwareFs";

describe("firmware file list", () => {
  it("knows the firmware's compiled files and their source names", () => {
    expect(isFirmwareFile("/ports_view.mpy")).toBe(true);
    expect(isFirmwareFile("/ports_view.py")).toBe(true);
    expect(isFirmwareFile("/lib/mpu6050.mpy")).toBe(true);
    expect(isFirmwareFile("/main.py")).toBe(false);
    expect(isFirmwareFile("/lib/util.py")).toBe(false);
  });

  it("derives every folder holding firmware files", () => {
    expect([...FIRMWARE_DIRS]).toEqual(expect.arrayContaining(["/lib", "/lib/dfrobot", "/lib/dfrobot/gravity", "/icons"]));
    expect(holdsFirmwareFiles("/")).toBe(false);
    expect(holdsFirmwareFiles("/stuff")).toBe(false);
  });
});
