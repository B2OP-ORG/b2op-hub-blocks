// The board a project file is written for, which decides the blocks the
// toolbox offers: the board of the role running the file, else the
// project's board, else the connected board type when there is exactly one,
// else the B2OP Hub.

import type { MultiFileProject } from "../project/format";
import { B2OP_HUB_MODEL, boardProfile, type BoardProfile } from "./boards";
import { t } from "../i18n";

export type BoardSource = "role" | "project" | "connected" | "default";

export interface EffectiveBoard {
  /** HELLO board_name. */
  modelName: string;
  /** null for a model this browser doesn't know (no block filtering then). */
  profile: BoardProfile | null;
  source: BoardSource;
  /** The role the board comes from (source "role"). */
  role?: string;
}

/**
 * Board for `fileName` in `p`. `connected`: profiles of the connected devices
 * that run programs (their HELLO is the freshest data for their model).
 */
export function effectiveBoard(p: MultiFileProject, fileName: string | null, connected: readonly BoardProfile[]): EffectiveBoard {
  const live = (model: string) => connected.find((c) => c.modelName === model) ?? boardProfile(model);
  const role = fileName ? p.targets.find((t) => t.entry === fileName && t.board) : undefined;
  if (role?.board) return { modelName: role.board, profile: live(role.board), source: "role", role: role.role };
  if (p.settings.board) return { modelName: p.settings.board, profile: live(p.settings.board), source: "project" };
  const models = [...new Set(connected.map((c) => c.modelName))];
  if (models.length === 1) return { modelName: models[0], profile: live(models[0]), source: "connected" };
  return { modelName: B2OP_HUB_MODEL, profile: live(B2OP_HUB_MODEL), source: "default" };
}

/** Why this board is used, for tooltips. */
export function boardSourceText(b: EffectiveBoard): string {
  switch (b.source) {
    case "role": return t("board.sourceRole", { role: b.role ?? "" });
    case "project": return t("board.sourceProject");
    case "connected": return t("board.sourceConnected");
    case "default": return t("board.sourceDefault");
  }
}
