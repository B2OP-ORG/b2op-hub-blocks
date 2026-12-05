import type { Section } from "../../types";

export const deviceErrors = {
  noHello: "Az eszköz nem válaszolt a hello kérésre ({{error}}). Biztosan B2OP hub, friss firmware-rel? Próbáld újracsatlakoztatni, vagy frissítsd a firmware-t.",
  noBoardCaps: "Az eszköz hello válasza nem tartalmazza a lap funkcióit és lábait. Frissítsd a hub firmware-ét.",
  noDriver: "Egyik eszközmeghajtó sem támogatja ezt a kapcsolattípust: {{kind}}",
  unsupported: "Nem támogatott eszköz: {{name}}",
  serialDevice: "Soros eszköz",
  noWebBluetooth: "Ez a böngésző nem támogatja a Web Bluetooth-t",
  noAdapter: "Nincs elérhető Bluetooth-adapter",
  nameTooLong: "Túl hosszú név (legfeljebb {{max}} bájt)",
} satisfies Section<"deviceErrors">;
