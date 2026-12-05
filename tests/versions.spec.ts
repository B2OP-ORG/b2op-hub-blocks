import { describe, expect, it } from "vitest";
import { compareVersions, offeredUpdate, versionRoot } from "../src/version/versions";

describe("compareVersions", () => {
  it("compares numerically", () => {
    expect(compareVersions("2.10.0", "2.9.1")).toBe(1);
    expect(compareVersions("2.6.0", "2.6.0")).toBe(0);
    expect(compareVersions("2.6", "2.6.1")).toBe(-1);
  });
  it("sorts a pre-release before its release", () => {
    expect(compareVersions("2.7.0-beta.1", "2.7.0")).toBe(-1);
    expect(compareVersions("2.7.0-beta.2", "2.7.0-beta.1")).toBe(1);
    expect(compareVersions("2.7.0-beta", "2.6.9")).toBe(1);
  });
});

describe("versionRoot", () => {
  it("finds the site root of a versioned build", () => {
    expect(versionRoot("/v/2.6.0/")).toBe("/");
    expect(versionRoot("/code/v/2.6.0/index.html")).toBe("/code/");
  });
  it("is null outside the versioned layout", () => {
    expect(versionRoot("/")).toBeNull();
    expect(versionRoot("/index.html")).toBeNull();
    expect(versionRoot("/v/2.6.0/sub/")).toBeNull();
  });
});

describe("offeredUpdate", () => {
  const index = { latest: "2.8.0", versions: [{ version: "2.8.0" }, { version: "2.7.0" }] };
  it("offers a newer latest", () => expect(offeredUpdate(index, "2.7.0", null)).toBe("2.8.0"));
  it("not when current is latest or newer", () => {
    expect(offeredUpdate(index, "2.8.0", null)).toBeNull();
    expect(offeredUpdate(index, "2.9.0", null)).toBeNull();
  });
  it("not when that version was skipped, but again for a newer one", () => {
    expect(offeredUpdate(index, "2.7.0", "2.8.0")).toBeNull();
    expect(offeredUpdate(index, "2.7.0", "2.7.5")).toBe("2.8.0");
  });
});
