// Single app-wide zustand store, composed from slices.

import { create } from "zustand";
import { createDevicesSlice } from "./devicesSlice";
import { createFoldersSlice } from "./foldersSlice";
import { createFilesSlice } from "./filesSlice";
import { createProjectsSlice } from "./projectsSlice";
import { createSettingsSlice } from "./settingsSlice";
import { createTargetsSlice } from "./targetsSlice";
import { createUiSlice } from "./uiSlice";
import type { AppState } from "./types";

export { EXAMPLE_PREVIEW_ID } from "./types";
export type { AppState, ConsoleEntry, ExtraTab, NewFileInput, TransferState } from "./types";
export type { DeviceSession, KnownDevice, LiveState } from "./devicesSlice";
export { EMPTY_LIVE } from "./devicesSlice";
export * from "./deviceSelectors";
export type { RootInfo } from "./foldersSlice";
export { pickedFolderKind } from "./foldersSlice";
export type { NewProjectTarget } from "./projectsSlice";

export const useApp = create<AppState>()((...a) => ({
  ...createProjectsSlice(...a),
  ...createFilesSlice(...a),
  ...createDevicesSlice(...a),
  ...createTargetsSlice(...a),
  ...createFoldersSlice(...a),
  ...createUiSlice(...a),
  ...createSettingsSlice(...a),
}));
