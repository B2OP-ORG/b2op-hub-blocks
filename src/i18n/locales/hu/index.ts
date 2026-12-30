// Hungarian UI strings. Missing keys fall back to English (see docs/I18N.md).
// Informal address ("te"), like Blockly's Hungarian blocks.

import type { Translation } from "../../types";
import { app } from "./app";
import { blockFields } from "./blockFields";
import { blocks } from "./blocks";
import { board } from "./board";
import { common } from "./common";
import { components } from "./components";
import { consoleMessages } from "./console";
import { desktop } from "./desktop";
import { device } from "./device";
import { deviceErrors } from "./deviceErrors";
import { deviceFiles } from "./deviceFiles";
import { devices } from "./devices";
import { docs } from "./docs";
import { editors } from "./editors";
import { examples } from "./examples";
import { explorer } from "./explorer";
import { files } from "./files";
import { firmware } from "./firmware";
import { hints } from "./hints";
import { image } from "./image";
import { inspector } from "./inspector";
import { live } from "./live";
import { modeSwitch } from "./modeSwitch";
import { projects } from "./projects";
import { props } from "./props";
import { remote } from "./remote";
import { hubs } from "./hubs";
import { hubsDialog } from "./hubsDialog";
import { run } from "./run";
import { runs } from "./runs";
import { scene } from "./scene";
import { sceneEditor } from "./sceneEditor";
import { settings } from "./settings";
import { sidebar } from "./sidebar";
import { storage } from "./storage";
import { toolbox } from "./toolbox";
import { version } from "./version";
import { workspace } from "./workspace";

export const hu = {
  app,
  blockFields,
  blocks,
  board,
  common,
  components,
  console: consoleMessages,
  desktop,
  device,
  deviceErrors,
  deviceFiles,
  devices,
  docs,
  editors,
  examples,
  explorer,
  files,
  firmware,
  hints,
  image,
  inspector,
  live,
  modeSwitch,
  projects,
  props,
  remote,
  hubs,
  hubsDialog,
  run,
  runs,
  scene,
  sceneEditor,
  settings,
  sidebar,
  storage,
  toolbox,
  version,
  workspace,
} satisfies Translation;
