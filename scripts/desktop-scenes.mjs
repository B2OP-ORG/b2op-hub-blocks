// Golden files for the desktop app's scenes (desktop/src/scene): scene files as the web app reads
// them (src/scene/model.ts parseScene), writes them back (JSON.stringify) and turns them into
// Python (src/scene/codegen.ts sceneToPython). The C++ port must give the same bytes. Used by
// export-desktop.mjs.
//
// desktop/tests/data/golden/scenes.json: { cases: [{ name, module, header, doc, python }] }
//   header  the scene JSON as a file holds it (some with missing or broken parts)
//   doc     JSON.stringify(parseScene(header)), or null when it does not read
//   python  sceneToPython(parsed, module)

import path from "node:path";
import { fileURLToPath } from "node:url";

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");

export const sceneGoldenExporters = [
  { file: "scenes.json", data: async (load) => collectScenes(load) },
];

/** xorshift32 with a fixed seed. */
function rng(seed) {
  let s = seed >>> 0 || 1;
  const next = () => {
    s ^= s << 13; s >>>= 0;
    s ^= s >>> 17;
    s ^= s << 5; s >>>= 0;
    return s / 0x100000000;
  };
  return { next, int: (n) => Math.floor(next() * n), pick: (xs) => xs[Math.floor(next() * xs.length)], chance: (p) => next() < p };
}

/** Values every optional property is tried with (absent stays the other choice). */
const PROPS = {
  hidden: [true, false],
  angle: [30, 90, 359, -45, 400, 12.6],
  color: ["#ff8800", "#ABCDEF", "red", "#12345"],
  bg: ["#102030", "nope"],
  border: [0, 3, 2.5],
  borderColor: ["#00ff00"],
  radius: [0, 6],
  font: [14, 16, 24],
  align: ["left", "center", "right"],
  opacity: [0, 37, 100, 150, -5],
  letterSpace: [0, 2],
  lineSpace: [3],
  text: ["Hi", "Árvíztűrő \"quoted\" \\ back\nnew line\ttab", ""],
  longMode: ["wrap", "dots", "scroll", "circular", "clip"],
  min: [-50, 10],
  max: [5, 200],
  value: [0, 3, 75, 2.5, -1],
  checked: [true, false],
  items: [[], ["One"], ["A", "B \"b\"", "Ünő"]],
  icons: [["PLAY", "", "BELL"], []],
  points: [[[0, 0], [30, 10], [10, 25]], [[5, 5]], [[-4, 2], [20, -6]]],
  closed: [true, false],
  stretch: [true, false],
  width: [1, 5, 0],
  rounded: [true, false],
  dashWidth: [4],
  dashGap: [3],
  startAngle: [0, 90, 270],
  endAngle: [180, 360, 45],
  crop: [{ x: 5, y: 5, w: 20, h: 20 }, { x: 0, y: 0, w: 1000, h: 1000 }, { x: -3, y: 10, w: 0, h: 7.4 }, { x: 60, y: 60, w: 5, h: 5 }],
  rotation: [0, 45, 180],
  arcMode: ["normal", "symmetrical", "reverse"],
  barMode: ["normal", "symmetrical"],
  spinTime: [500],
  spinArc: [90],
  src: ["image.png", "/sd/pic.png", "imgs/a b.png"],
  keepAspect: [false],
  values: [[], [5], [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]],
  chartType: ["line", "bar"],
  pointCount: [2, 8, 1],
  ticks: [6],
  majorEvery: [2],
  cells: [[], [["x"]], [["a", "b", "c"], ["d"]]],
  barSize: [12, 30],
  tab: [0, 1, 5],
};

async function collectScenes(load) {
  const i18next = (await import("i18next")).default;
  await load("/src/i18n/index.ts");
  await i18next.changeLanguage("en");
  const model = await load("/src/scene/model.ts");
  const { sceneToPython } = await load("/src/scene/codegen.ts");
  const kinds = Object.keys(model.KIND_LABEL);
  const cases = [];
  let uid = 0;
  const widget = (kind, extra = {}, doc = { widgets: [] }) => {
    const w = { uid: `u${uid++}`, kind, name: model.uniqueName(kind, doc), x: 4, y: 6, ...model.defaultsFor(kind), ...extra };
    doc.widgets.push(w);
    return w;
  };
  const add = (name, raw, module = "scene") => {
    const header = JSON.stringify(raw);
    let doc = null;
    let python = null;
    try {
      const parsed = model.parseScene(header);
      doc = JSON.stringify(parsed);
      python = sceneToPython(parsed, module);
    } catch {
      // A file that does not read: only the failure is compared.
    }
    cases.push({ name, module, header, doc, python });
  };
  const scene = (widgets, bg = "#000000") => ({ format: "b2op-scene", version: 1, bg, widgets });

  // Every kind with its defaults, alone and all together.
  for (const kind of kinds) {
    const doc = { widgets: [] };
    widget(kind, {}, doc);
    add(`kind ${kind}`, scene(doc.widgets));
  }
  {
    const doc = { widgets: [] };
    for (const kind of kinds) widget(kind, { x: 3 * doc.widgets.length, y: 2 * doc.widgets.length }, doc);
    add("every kind", scene(doc.widgets, "#223344"), "screens.menu");
  }

  // Every property on every kind: one widget per value.
  for (const kind of kinds) {
    const doc = { widgets: [] };
    for (const [prop, values] of Object.entries(PROPS)) {
      if (prop === "tab") continue;
      for (const value of values) widget(kind, { [prop]: value }, doc);
    }
    add(`properties ${kind}`, scene(doc.widgets));
  }

  // Containers, tabs, rotation and cropping together.
  for (const container of model.CONTAINER_KINDS) {
    const doc = { widgets: [] };
    const outer = widget(container, { angle: 20 }, doc);
    const inner = widget("panel", { parent: outer.uid, tab: 1, x: 10, y: 5 }, doc);
    widget("label", { parent: inner.uid, text: "in" }, doc);
    for (const tab of PROPS.tab) widget("button", { parent: outer.uid, tab }, doc);
    widget("arc", { parent: outer.uid, crop: { x: 4, y: 4, w: 30, h: 20 }, angle: 45, stretch: true, w: 80, h: 40 }, doc);
    widget("arcline", { parent: outer.uid, crop: { x: 2, y: 0, w: 20, h: 40 }, angle: 90 }, doc);
    widget("arcline", { parent: outer.uid, angle: 30, w: 60, h: 20 }, doc);
    widget("line", { parent: "missing", closed: true, bg: "#ff0000", points: [[0, 0], [40, 0], [40, 30], [20, 10], [0, 30]] }, doc);
    // A child listed before its container.
    doc.widgets.unshift({ uid: `u${uid++}`, kind: "led", name: "first", parent: inner.uid, x: 1, y: 1, w: 8, h: 8 });
    add(`containers ${container}`, scene(doc.widgets));
  }

  // Files with missing or broken parts, newer versions, unknown members.
  add("empty", scene([]));
  add("missing sizes", { format: "b2op-scene", version: 1, widgets: [{ uid: "a", kind: "label", name: "l" }, { uid: "b", kind: "bar", name: "b", x: "7" }] });
  add("bad widgets", { format: "b2op-scene", widgets: [null, 5, { kind: "label" }, { name: "x" }, { uid: "c", kind: "from_the_future", name: "z", x: 1, y: 1, w: 5, h: 5 }, { uid: "d", kind: "label", name: "ok", x: 1, y: 2, w: 3, h: 4, extra: { a: [1, 2] } }], bg: 7, more: true });
  add("not a scene", { format: "something", widgets: [] });
  add("newer", { format: "b2op-scene", version: 2, widgets: [] });
  add("no widgets", { format: "b2op-scene", version: 1 });
  cases.push({ name: "not json", module: "scene", header: "{oops", doc: null, python: null });

  // Random scenes.
  const r = rng(20261222);
  const propNames = Object.keys(PROPS).filter((p) => p !== "tab");
  for (let n = 0; n < 40; n++) {
    const doc = { widgets: [] };
    const count = 1 + r.int(14);
    for (let i = 0; i < count; i++) {
      const kind = r.pick(kinds);
      const extra = { x: r.int(170) - 5, y: r.int(140) - 5 };
      if (r.chance(0.3)) { extra.w = 1 + r.int(150); extra.h = 1 + r.int(120); }
      for (let k = r.int(5); k > 0; k--) {
        const prop = r.pick(propNames);
        extra[prop] = r.pick(PROPS[prop]);
      }
      const containers = doc.widgets.filter((w) => model.CONTAINER_KINDS.includes(w.kind));
      if (containers.length && r.chance(0.5)) {
        const p = r.pick(containers);
        extra.parent = p.uid;
        if (p.kind === "tabview") extra.tab = r.pick(PROPS.tab);
      }
      widget(kind, extra, doc);
    }
    add(`random ${n}`, scene(doc.widgets, r.pick(["#000000", "#ffffff", "#3a6f9e"])), r.chance(0.3) ? "screens.random" : "scene");
  }
  return { cases };
}
