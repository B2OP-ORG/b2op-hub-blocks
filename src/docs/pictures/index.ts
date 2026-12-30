// Pictures of the guides. A guide names one by what it shows, in a paragraph of its own:
//
//   ![A motor turning for two seconds](picture:blocks/motor-run)
//
// The files are generated (npm run guide-pictures) from what is in sources/:
//
//   blocks/<name>.<lang>.png                      blocks, transparent, for both themes
//   screens/<name>.png                            the hub's screen, one for everything
//   app/<name>.<web|desktop>.<lang>.<theme>.png   the app itself
//
// The desktop app finds them with the same rules in desktop/src/docs/Pictures.cpp.

const files = import.meta.glob(["./blocks/*.png", "./screens/*.png", "./app/*.web.*.png"], { query: "?url", import: "default", eager: true }) as Record<string, string>;

export interface Picture {
  url: string;
  /** Pixels of the file per CSS pixel. */
  density: number;
}

/** File of a picture relative to this folder (without a language where there is only one). */
function fileOf(name: string, lang: string, dark: boolean): string | null {
  if (!/^(blocks|screens|app)\/[a-z0-9-]+$/.test(name)) return null;
  if (name.startsWith("screens/")) return `./${name}.png`;
  if (name.startsWith("app/")) return `./${name}.web.${lang}.${dark ? "dark" : "light"}.png`;
  return `./${name}.${lang}.png`;
}

/** The picture in this language, or in English; null when there is none. */
export function findPicture(name: string, lang: string, dark: boolean): Picture | null {
  for (const l of [lang, "en"]) {
    const file = fileOf(name, l, dark);
    const url = file && files[file];
    if (url) return { url, density: name.startsWith("app/") ? 1.5 : 2 };
  }
  return null;
}
