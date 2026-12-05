import { describe, expect, it } from "vitest";
import { createElement } from "react";
import { render } from "@testing-library/react";
import { Trans } from "react-i18next";
import i18n, { LANGUAGES, resolveLanguage, t } from "../src/i18n";
import { checkTranslation, flatten } from "../src/i18n/check";
import { en } from "../src/i18n/locales/en";
import type { Translation } from "../src/i18n/types";
import { guides } from "../src/docs/guides";

describe("resolveLanguage", () => {
  const avail = ["en", "hu", "pt-BR"];
  it("uses an available explicit setting", () => {
    expect(resolveLanguage("hu", ["en-US"], avail)).toBe("hu");
    expect(resolveLanguage("pt-br", [], avail)).toBe("pt-BR");
  });
  it("follows the browser for auto / unknown settings", () => {
    expect(resolveLanguage("auto", ["de-DE", "hu-HU", "en"], avail)).toBe("hu");
    expect(resolveLanguage("xx", ["pt-PT"], avail)).toBe("pt-BR");
    expect(resolveLanguage("auto", ["en-GB"], avail)).toBe("en");
  });
  it("falls back to English", () => {
    expect(resolveLanguage("auto", ["ja"], avail)).toBe("en");
    expect(resolveLanguage("auto", [], avail)).toBe("en");
  });
});

describe("English catalog", () => {
  it("is loaded synchronously", () => {
    expect(t("settings.title")).toBe("Settings");
    expect(t("settings.code.tabSizeOption", { count: 1 })).toBe("1 space");
    expect(t("settings.code.tabSizeOption", { count: 4 })).toBe("4 spaces");
  });
  it("has no empty messages", () => {
    for (const [k, v] of Object.entries(flatten(en))) expect(v.trim(), k).not.toBe("");
  });
  it("renders basic HTML and entities in <Trans>", () => {
    const { container } = render(createElement(Trans, { i18nKey: "settings.device.uploadsNote" }));
    expect(container.querySelector("code")?.textContent).toBe("/sd/<project-name>/");
  });
});

describe("translations", () => {
  it("every registered language loads and matches English", async () => {
    for (const lang of LANGUAGES) {
      const tr = (await lang.messages()) as Parameters<typeof checkTranslation>[1];
      const report = checkTranslation(en, tr);
      expect(report.unknown, `${lang.code}: unknown keys`).toEqual([]);
      expect(report.mismatched, `${lang.code}: placeholders / tags`).toEqual([]);
      if (report.missing.length) console.info(`[i18n] ${lang.code}: ${report.missing.length} messages not translated yet (English shown)`);
      expect(Object.keys(await lang.blockly()).length, `${lang.code}: Blockly messages`).toBeGreaterThan(100);
    }
  });

  it("reports missing, unknown and mismatched messages", () => {
    const fake = {
      common: { ok: "Rendben", cancle: "Mégse" },
      settings: {
        visual: { moveLeft: "{{tol}} balra" },
        device: { allowRootHelp: "Böngészés a / mappában." },
        code: { tabSizeOption_one: "egy szóköz", tabSizeOption_few: "{{count}} szóközök" },
      },
    };
    const r = checkTranslation(en, fake);
    expect(r.unknown).toEqual(["common.cancle"]);
    expect(r.mismatched.map((m) => m.key)).toEqual(["settings.visual.moveLeft", "settings.device.allowRootHelp"]);
    expect(r.missing).toContain("common.cancel");
    expect(r.missing).not.toContain("settings.code.tabSizeOption");
  });

  it("type-checks translations against English", () => {
    const ok: Translation = { common: { ok: "Rendben" }, settings: { code: { tabSizeOption_few: "{{count}} spacje" } } };
    // @ts-expect-error unknown key
    const bad: Translation = { common: { okk: "x" } };
    expect([ok, bad]).toHaveLength(2);
  });

  it("falls back to English for missing keys of another language", async () => {
    i18n.addResourceBundle("xx", "translation", { common: { ok: "Okey" } }, true, true);
    await i18n.changeLanguage("xx");
    try {
      expect(t("common.ok")).toBe("Okey");
      expect(t("common.cancel")).toBe("Cancel");
    } finally {
      await i18n.changeLanguage("en");
    }
  });
});

describe("block texts", () => {
  it("every block has a message whose %N slots match its inputs", async () => {
    const { BLOCK_DEFS, localizeBlock } = await import("../src/blocks/index");
    for (const def of BLOCK_DEFS) {
      const b = localizeBlock(def) as { message0: string; args0?: unknown[] };
      const slots = [...b.message0.matchAll(/%(\d+)/g)].map((m) => Number(m[1])).sort((x, y) => x - y);
      expect(slots, def.type).toEqual((b.args0 ?? []).map((_, i) => i + 1));
    }
    // No catalog entry without a block.
    const types = new Set(BLOCK_DEFS.map((d) => d.type));
    expect(Object.keys(en.blocks).filter((k) => k !== "options" && !types.has(k))).toEqual([]);
  });

  it("translates dropdown labels and keeps values", async () => {
    const { BLOCK_DEFS, localizeBlock } = await import("../src/blocks/index");
    const color = localizeBlock(BLOCK_DEFS.find((d) => d.type === "color_literal")!) as { args0: { options: [string, string][] }[] };
    expect(color.args0[0].options).toContainEqual(["light blue", "LIGHTBLUE"]);
    const log = localizeBlock(BLOCK_DEFS.find((d) => d.type === "hub_log_level")!) as { args0: { options: [string, string][] }[] };
    expect(log.args0[0].options[0]).toEqual(["error", "0"]);
    i18n.addResourceBundle("xx", "translation", { blocks: { options: { COLOR: { LIGHTBLUE: "világoskék" } }, color_literal: { message: "szín %1" } } }, true, true);
    await i18n.changeLanguage("xx");
    try {
      const c = localizeBlock(BLOCK_DEFS.find((d) => d.type === "color_literal")!) as { message0: string; args0: { options: [string, string][] }[] };
      expect(c.message0).toBe("szín %1");
      expect(c.args0[0].options).toContainEqual(["világoskék", "LIGHTBLUE"]);
      expect(c.args0[0].options).toContainEqual(["red", "RED"]);
    } finally {
      await i18n.changeLanguage("en");
    }
  });
});

describe("guides", () => {
  it("are English when not translated", () => {
    expect(guides().every((g) => g.lang === "en")).toBe(true);
  });
});
