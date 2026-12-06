import type { Section } from "../../types";

export const blockFields = {
  none: "(nincs)",
  notDefined: "{{name}} (nincs definiálva)",
  remotePick: {
    any: "Válassz egy távirányító-vezérlőt vagy -kijelzőt.",
    indicator: "Válassz egy távirányító-kijelzőt.",
    control: "Válassz egy távirányító-vezérlőt.",
    number: "Válassz egy szám típusú távirányító-vezérlőt.",
    bool: "Válassz egy be/ki távirányító-vezérlőt.",
    text: "Válassz egy szöveges távirányító-vezérlőt.",
  },
  remoteMissing: {
    any: "„{{name}}” nem vezérlő vagy kijelző a távirányítóban.",
    indicator: "„{{name}}” nem kijelző a távirányítóban.",
    control: "„{{name}}” nem vezérlő a távirányítóban.",
    number: "„{{name}}” nem szám típusú vezérlő a távirányítóban.",
    bool: "„{{name}}” nem be/ki vezérlő a távirányítóban.",
    text: "„{{name}}” nem szöveges vezérlő a távirányítóban.",
  },
  remoteWrongKind: {
    number: "„{{name}}” szám típusú vezérlő: használd a hozzá illő távirányító-blokkot.",
    bool: "„{{name}}” be/ki vezérlő: használd a hozzá illő távirányító-blokkot.",
    text: "„{{name}}” szöveges vezérlő: használd a hozzá illő távirányító-blokkot.",
  },
  pickScene: "Válassz egy jelenetet.",
  pickWidget: "Válassz egy elemet a jelenetből.",
  noScene: "Nincs „{{scene}}” nevű jelenet.",
  noWidget: "A(z) „{{scene}}” jelenetben nincs „{{name}}” nevű elem.",
  wrongWidget: "„{{name}}” típusa {{kind}}: ez a blokk nem működik vele.",
  insideEvent: "Ezt egy „amikor … elemet használják” blokkon belül használd.",
  bootPin: " (boot láb)",
  pinNotOnBoard: "GPIO {{pin}} (nincs ezen az eszközön)",
  notBoardPin: "A GPIO {{pin}} nem tartozik az eszköz lábai közé.",
  notAnalogPin: "A GPIO {{pin}} nem tartozik az eszköz analóg lábai közé.",
} satisfies Section<"blockFields">;
