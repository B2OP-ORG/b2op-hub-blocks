import type { Section } from "../../types";

export const docs = {
  guideGroups: {
    startHere: "Kezdd itt",
    hub: "A hub",
    lego: "LEGO-eszközök",
  },
  guide: "Útmutató",
  back: "Vissza",
  allDocs: "Teljes súgó",
  openInTab: "Megnyitás szerkesztőfülön",
  search: "Keresés a súgóban",
  searchPlaceholder: "Keresés a súgóban…",
  clearSearch: "Keresés törlése",
  nothingFound: "Nincs találat erre: „{{query}}”.",
  reference: "Referencia",
  copy: "Másolás",
  copyCode: "Kód másolása",
  copied: "Másolva!",
  missingPage: "Ez az oldal nem létezik.",
} satisfies Section<"docs">;
