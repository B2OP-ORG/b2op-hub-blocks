import { describe, expect, it } from "vitest";
import { b2opBleFilters, B2OP_MFR_COMPANY } from "../src/device/transport/ble";

describe("b2opBleFilters", () => {
  it("matches 1.3 hubs by manufacturer data and older ones by name prefix", () => {
    const f = b2opBleFilters();
    expect(f[0].manufacturerData?.[0].companyIdentifier).toBe(B2OP_MFR_COMPANY);
    expect(Array.from(f[0].manufacturerData?.[0].dataPrefix as Uint8Array)).toEqual([0x42, 0x32]);
    expect(f.slice(1)).toEqual([{ namePrefix: "B2OP" }, { namePrefix: "Hub" }]);
  });

  it("with a name lists only hubs with that exact name or prefix", () => {
    expect(b2opBleFilters("  Rex ")).toEqual([{ name: "Rex" }, { namePrefix: "Rex" }]);
    expect(b2opBleFilters("   ")).toHaveLength(3);
  });
});
