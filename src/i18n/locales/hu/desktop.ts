import type { Section } from "../../types";

export const desktop: Section<"desktop"> = {
  menu: {
    file: "Fájl",
    view: "Nézet",
    help: "Súgó",
    panels: "Panelek",
  },

  commands: {
    newText: "Új szövegfájl",
    closeEditor: "Szerkesztő bezárása",
    nextEditor: "Következő szerkesztő",
    previousEditor: "Előző szerkesztő",
    settings: "Beállítások…",
    quit: "Kilépés",
    palette: "Parancspaletta…",
    darkMode: "Sötét mód",
    zoomIn: "Nagyítás",
    zoomOut: "Kicsinyítés",
    zoomReset: "Eredeti méret",
    resetLayout: "Elrendezés visszaállítása",
    about: "A B2OP Hub Editor névjegye",
    togglePanel: "Panel: {{panel}}",
  },

  panels: {
    console: "Konzol",
    explorerEmpty: "Nincs megnyitva projekt.",
    devicesEmpty: "Nincs csatlakoztatva hub.",
    consoleEmpty: "Itt jelenik meg a programok kimenete.",
    inspectorEmpty: "Nincs semmi kijelölve.",
    editorsEmpty: "Nincs megnyitva fájl.",
  },

  palette: {
    placeholder: "Írj be egy parancsot",
    noMatch: "Nincs ilyen parancs",
  },

  editor: {
    untitled: "Névtelen {{number}}",
    closeTitle: "Bezárod ezt: {{name}}?",
    closeBody: "A módosításai elvesznek.",
    quitTitle: "Kilépsz mentés nélkül?",
    quitBody_one: "{{count}} fájlnak vannak mentetlen módosításai. Ezek elvesznek.",
    quitBody_other: "{{count}} fájlnak vannak mentetlen módosításai. Ezek elvesznek.",
    discard: "Módosítások elvetése",
  },

  picker: {
    fileName: "Fájlnév",
    parentFolder: "Szülőmappa",
    home: "Saját mappa",
    emptyFolder: "Ez a mappa üres.",
    cannotRead: "Ez a mappa nem olvasható.",
    chooseFolder: "Mappa kiválasztása",
    replaceTitle: "Lecseréled ezt: {{name}}?",
    replaceBody: "Ebben a mappában már van ilyen nevű fájl.",
    replace: "Csere",
    save: "Mentés",
  },

  settings: {
    search: "Keresés a beállításokban",
    noMatch: "Nincs a(z) „{{query}}” keresésnek megfelelő beállítás.",
    shortcuts: "Billentyűparancsok",
    tools: "Eszközök",
    zoom: "Nagyítás",
    zoomHelp: "Az egész ablakot nagyítja, a kijelző méretezésén felül.",
    drawing: "Megjelenítés",
    renderer: "Rajzolás ezzel",
    rendererHelp: "Az <b>Automatikus</b> a videokártyát használja, ha működik. Válaszd a <b>processzort</b>, ha az ablak villog vagy üres marad. Most használatban: {{current}}.",
    rendererAuto: "Automatikus",
    rendererGpu: "Videokártya",
    rendererSoftware: "Processzor",
    autoReconnectHelp: "A megszakadt kapcsolatú hubok és a projekt hubjai maguktól újra csatlakoznak, amikor elérhetők. Amelyiket te választod le, az leválasztva marad, amíg újra nem csatlakoztatod.",
    saveFailed: "A beállításokat nem sikerült menteni.",
    ignoredTitle: "A beállításfájl nem olvasható",
    ignoredBody: "A program az alapbeállításokkal indul. A régi fájl megmaradt ezen a néven: {{file}}.",
  },

  shortcuts: {
    note: "Kattints egy billentyűparancsra a módosításához, majd nyomd le az új billentyűket. Az Escape megszakítja, a Delete törli a billentyűparancsot.",
    pressKeys: "Nyomd le a billentyűket…",
    none: "Nincs",
    conflict: "Már használja ez: „{{command}}”",
    needsModifier: "A betűkhöz és számokhoz Ctrl vagy Alt kell",
    reset: "Alapértelmezett használata",
  },

  tools: {
    note: "Programok, amelyeket az alkalmazás használ, de nem tartalmaz. A csomagban, a <code>PATH</code> mappáiban és a szokásos helyeken keresi őket.",
    pythonHelp: "Élő módban ezen a számítógépen futtatja a programokat.",
    esptoolHelp: "Firmware telepítése USB-n keresztül.",
    tyHelp: "Kódkiegészítés és hibaellenőrzés a Python-szerkesztőben.",
    searching: "Keresés…",
    found: "{{version}} verzió, {{origin}}",
    originSettings: "itt kiválasztva",
    originBundled: "a csomag része",
    originPath: "a PATH alapján",
    originWellKnown: "a szokásos helyen",
    choose: "Kiválasztás…",
    automatic: "Automatikus keresés",
    searchAgain: "Keresés újra",
  },

  notices: {
    gpuFailed: "A videokártya nem működik tovább. Az ablakot mostantól a processzor rajzolja.",
    dismiss: "Elrejtés",
  },

  about: {
    version: "{{version}} verzió",
    licence: "Szabad szoftver a GNU Affero General Public License 3-as vagy újabb verziója alatt.",
    drawing: "Megjelenítés: {{renderer}}",
  },

  errors: {
    fileRead: "Nem olvasható: {{file}}",
    fileWrite: "Nem írható: {{file}}",
    drawing: "Az ablak nem jeleníthető meg.",
    invalidJson: "A fájl sérült.",
    directories: "Nem található a beállítások és adatok mappája.",
    programNotFound: "Nem található: {{program}}",
    programStart: "Nem indítható el: {{program}}",
    programTimeout: "Nem válaszol: {{program}}",
    toolNotFound: "Nem található: {{tool}}",
    toolBroken: "Nem működik: {{tool}}",
    toolTooOld: "A(z) {{tool}} {{version}} túl régi. Szükséges: {{needed}}.",
    toolTooNew: "A(z) {{tool}} {{version}} túl új. Szükséges: {{needed}}.",
    toolStorePlaceholder: "A(z) {{tool}} nincs telepítve. A Windowsban csak egy hivatkozás van a Microsoft Store-ra.",
  },
};
