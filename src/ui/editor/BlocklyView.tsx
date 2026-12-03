import * as Blockly from "blockly/core";
import { useEffect, useRef, useState, type ReactNode } from "react";
import { registerAllBlocks } from "../../blocks";
import { workspaceToPython } from "../../codegen/pythonGen";
import { buildToolbox, NEOPIXEL_CATEGORY, NEOPIXEL_CREATE_BUTTON, neopixelFlyout, remoteFlyout, REMOTE_CATEGORY, REMOTE_CREATE_BUTTON, SCENE_CATEGORY, SCENE_CREATE_BUTTON, sceneFlyout, variablesFlyout } from "../../blocks/toolbox";
import { createStripVariable, installBlocklyDialogs } from "../../blocks/dialogs";
import { autoShadowListener, fillAllShadows } from "../../blocks/autoShadow";
import { migrateWorkspaceState } from "../../blocks/migrate";
import { FieldRemoteName } from "../../blocks/defs/remote";
import { createRemoteName, onRemoteSymbolsChange } from "../../remote/registry";
import { FieldSceneRef } from "../../blocks/defs/scene";
import { createScene, onScenesChange } from "../../scene/registry";
import { friendlyTheme } from "./blocklyTheme";
import { boardWarning, type ToolboxBoard } from "../../blocks/boardFeatures";
import { FieldPin, setPinBoard } from "../../blocks/defs/pins";
import "./blockly-theme.css";

registerAllBlocks();
installBlocklyDialogs();

interface Props {
  initialState?: unknown;
  showAdvanced: boolean;
  /** Board the file is written for: toolbox filter + warnings on blocks it can't run (null: all blocks). */
  board?: ToolboxBoard | null;
  toolboxBlockScale?: number;
  onChange: (state: unknown, python: string) => void;
  /** Shown in the workspace's bottom-left corner, right of the toolbox. */
  corner?: ReactNode;
}

/**
 * Rewrite each toolbox category row to a Scratch-style chip:
 *   colored circle on top, label below. Blockly sets the row's inline
 *   background-color to the category colour; we copy that onto the icon
 *   span and clear the row's own bg so the label sits on a neutral chip.
 */
function styleToolboxCategories(host: HTMLElement) {
  const rows = host.querySelectorAll<HTMLElement>(".blocklyToolboxCategory");
  rows.forEach((row) => {
    // Blockly stores the category colour in borderLeft ("Nx solid <color>")
    // for LTR, borderRight for RTL. Capture once and mirror onto the icon.
    if (!row.dataset.categoryColor) {
      const src = row.style.borderLeftColor || row.style.borderRightColor;
      if (src) row.dataset.categoryColor = src;
    }
    const color = row.dataset.categoryColor;
    if (!color) return;
    const icon = row.querySelector<HTMLElement>(".blocklyToolboxCategoryIcon");
    if (icon && icon.style.backgroundColor !== color) icon.style.backgroundColor = color;
  });
}

function applyFlyoutScale(workspace: Blockly.WorkspaceSvg, scale: number) {
  const flyout = workspace.getFlyout();
  if (!flyout) return;
  // Override the per-instance scale getter so category re-shows respect it.
  (flyout as unknown as { getFlyoutScale: () => number }).getFlyoutScale = () => scale;
  const inner = flyout.getWorkspace();
  inner.setScale(scale);
  try {
    (flyout as unknown as { reflow?: () => void }).reflow?.();
    (flyout as unknown as { position?: () => void }).position?.();
  } catch { /* ignore */ }
}

/** The toolbox's HTML div (Blockly 12: "blocklyToolbox"; older: "blocklyToolboxDiv"). */
const TOOLBOX_SELECTOR = ".blocklyToolbox, .blocklyToolboxDiv";

/** Warning id of the "board can't run this block" message (other warnings keep theirs). */
const BOARD_WARNING = "board";

function applyBoardWarnings(blocks: Iterable<Blockly.Block>, board: ToolboxBoard | null): void {
  for (const b of blocks) {
    if (b.isInFlyout) continue;
    b.setWarningText(boardWarning(b.type, board), BOARD_WARNING);
  }
}

export function BlocklyView({ initialState, showAdvanced, board = null, toolboxBlockScale = 1, onChange, corner }: Props) {
  const [toolboxWidth, setToolboxWidth] = useState(0);
  const hostRef = useRef<HTMLDivElement>(null);
  const workspaceRef = useRef<Blockly.WorkspaceSvg | null>(null);
  const onChangeRef = useRef(onChange);
  onChangeRef.current = onChange;
  const scaleRef = useRef(toolboxBlockScale);
  scaleRef.current = toolboxBlockScale;
  const boardRef = useRef(board);
  boardRef.current = board;

  useEffect(() => {
    if (!hostRef.current) return;
    const host = hostRef.current;
    // Pin pickers (toolbox and loaded blocks) list this board's pins.
    setPinBoard(boardRef.current?.pins ?? null);
    const workspace = Blockly.inject(host, {
      toolbox: buildToolbox(showAdvanced, board),
      renderer: "zelos",
      theme: friendlyTheme,
      // Serve Blockly's sprites / sounds / cursors locally (public/media, copied
      // from node_modules/blockly/media). The default points at
      // blockly-demo.appspot.com, which the browser blocks (CORB).
      media: `${import.meta.env.BASE_URL}media/`,
      trashcan: true,
      grid: { spacing: 25, length: 3, colour: "#e2dcce", snap: false },
      zoom: { controls: true, wheel: true, startScale: 0.9, minScale: 0.4, maxScale: 2.0 },
      move: { scrollbars: true, drag: true, wheel: false },
    });
    workspaceRef.current = workspace;
    workspace.registerToolboxCategoryCallback("VARIABLE", (ws) => variablesFlyout(ws));
    workspace.registerToolboxCategoryCallback(REMOTE_CATEGORY, () => remoteFlyout() as Blockly.utils.toolbox.FlyoutDefinition);
    workspace.registerButtonCallback(REMOTE_CREATE_BUTTON, () => {
      void createRemoteName().then((sym) => {
        if (!sym) return;
        // The dialog closed the flyout: reopen the Remote category to show the new block.
        const tb = workspace.getToolbox() as Blockly.Toolbox | null;
        const item = tb?.getToolboxItems().find((i) => (i as Blockly.ToolboxCategory).getName?.() === "Remote");
        if (tb && item) tb.setSelectedItem(item);
        else workspace.refreshToolboxSelection();
      });
    });
    // The NeoPixel flyout's blocks use the strip made last with "Create strip…".
    let newStrip: string | undefined;
    workspace.registerToolboxCategoryCallback(NEOPIXEL_CATEGORY, (ws) =>
      neopixelFlyout(ws, boardRef.current, newStrip) as Blockly.utils.toolbox.FlyoutDefinition);
    workspace.registerButtonCallback(NEOPIXEL_CREATE_BUTTON, () => {
      void createStripVariable(workspace).then((name) => {
        if (!name) return;
        newStrip = name;
        // The dialog closed the flyout: reopen the NeoPixel category to show the strip.
        const tb = workspace.getToolbox() as Blockly.Toolbox | null;
        const item = tb?.getToolboxItems().find((i) => (i as Blockly.ToolboxCategory).getName?.() === "NeoPixel");
        if (tb && item) tb.setSelectedItem(item);
        else workspace.refreshToolboxSelection();
      });
    });
    workspace.registerToolboxCategoryCallback(SCENE_CATEGORY, () => sceneFlyout() as Blockly.utils.toolbox.FlyoutDefinition);
    workspace.registerButtonCallback(SCENE_CREATE_BUTTON, () => {
      void createScene().then((module) => {
        if (!module) return;
        const tb = workspace.getToolbox() as Blockly.Toolbox | null;
        const item = tb?.getToolboxItems().find((i) => (i as Blockly.ToolboxCategory).getName?.() === "Scenes");
        if (tb && item) tb.setSelectedItem(item);
        else workspace.refreshToolboxSelection();
      });
    });
    if (initialState) {
      try {
        Blockly.serialization.workspaces.load(migrateWorkspaceState(initialState) as object, workspace);
      } catch (e) {
        console.warn("Failed to load workspace state", e);
      }
      // Older projects / converted Python may have empty inputs: give them
      // default shadows (not an undoable edit).
      Blockly.Events.disable();
      try {
        fillAllShadows(workspace);
      } finally {
        Blockly.Events.enable();
      }
    }
    const shadowListener = autoShadowListener(workspace);
    workspace.addChangeListener(shadowListener);
    // Blocks the board can't run (loaded, pasted, dragged in): warn.
    applyBoardWarnings(workspace.getAllBlocks(false), boardRef.current);
    const boardListener = (e: Blockly.Events.Abstract) => {
      if (e.type !== Blockly.Events.BLOCK_CREATE) return;
      const ids = (e as Blockly.Events.BlockCreate).ids ?? [];
      applyBoardWarnings(ids.map((id) => workspace.getBlockById(id)).filter((b): b is Blockly.BlockSvg => !!b), boardRef.current);
    };
    workspace.addChangeListener(boardListener);
    // Set on cleanup: the queued initial call (and Blockly's queued events)
    // can run after dispose — StrictMode mounts twice in dev — and would save
    // the disposed, empty workspace over the file.
    let disposed = false;
    const listener = () => {
      if (disposed) return;
      const state = Blockly.serialization.workspaces.save(workspace);
      const py = workspaceToPython(workspace);
      onChangeRef.current(state, py);
    };
    // Workspace edits: UI events (selection, scrolling, zoom, drag in progress,
    // toolbox clicks) don't change the program. Blockly fires queued events in
    // one batch, so a burst (paste, delete a stack, load) is serialized and
    // generated once, right after the batch — still in the same task, so the
    // save can't land after the active file changed.
    let saveQueued = false;
    const changeListener = (e: Blockly.Events.Abstract) => {
      if (disposed || e.isUiEvent || saveQueued) return;
      saveQueued = true;
      queueMicrotask(() => {
        saveQueued = false;
        listener();
      });
    };
    workspace.addChangeListener(changeListener);
    // Fire once for initial preview.
    queueMicrotask(listener);

    // Remote controller names changed (layout edited): relabel / re-warn remote
    // blocks, refresh an open Remote flyout and regenerate (indicator ids / types).
    const offRemote = onRemoteSymbolsChange(() => {
      for (const b of workspace.getAllBlocks(false)) {
        const f = b.getField("NAME");
        if (!(f instanceof FieldRemoteName)) continue;
        f.forceRerender();
        (b as unknown as { onchange?: (e: unknown) => void }).onchange?.call(b, null);
      }
      workspace.refreshToolboxSelection();
      listener();
    });

    // Scenes changed (scene edited / added / removed): relabel / re-warn scene
    // blocks, refresh an open Scenes flyout and regenerate (widget kinds).
    const offScenes = onScenesChange(() => {
      for (const b of workspace.getAllBlocks(false)) {
        const f = b.getField("SCENE") ?? b.getField("WIDGET");
        if (!(f instanceof FieldSceneRef)) continue;
        f.forceRerender();
        (b as unknown as { onchange?: (e: unknown) => void }).onchange?.call(b, null);
      }
      workspace.refreshToolboxSelection();
      listener();
    });

    // Initial toolbox chip styling + flyout scale.
    const restyle = () => {
      styleToolboxCategories(host);
      applyFlyoutScale(workspace, scaleRef.current);
    };
    queueMicrotask(restyle);

    // Re-apply chip styling if Blockly rewrites tree row bg (e.g. selection).
    const toolboxDiv = host.querySelector<HTMLElement>(TOOLBOX_SELECTOR);
    const observer = toolboxDiv
      ? new MutationObserver(() => styleToolboxCategories(host))
      : null;
    observer?.observe(toolboxDiv!, { attributes: true, attributeFilter: ["style"], subtree: true, childList: true });
    // Track the toolbox width so `corner` sits beside it, not under it.
    // Its right edge (scrollbar included), relative to the host. Looked up on
    // every measure: Blockly may not have attached it yet at this point.
    let observedToolbox: Element | null = null;
    const measure = () => {
      const tb = host.querySelector<HTMLElement>(TOOLBOX_SELECTOR);
      if (!tb) return;
      if (tb !== observedToolbox) {
        observedToolbox = tb;
        sizer.observe(tb);
      }
      setToolboxWidth(Math.max(0, Math.ceil(tb.getBoundingClientRect().right - host.getBoundingClientRect().left)));
    };
    const sizer = new ResizeObserver(measure);
    sizer.observe(host);
    const measureFrame = requestAnimationFrame(measure);

    return () => {
      disposed = true;
      offRemote();
      offScenes();
      observer?.disconnect();
      sizer.disconnect();
      cancelAnimationFrame(measureFrame);
      workspace.removeChangeListener(changeListener);
      workspace.removeChangeListener(shadowListener);
      workspace.removeChangeListener(boardListener);
      workspace.dispose();
      workspaceRef.current = null;
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  // Rebuild toolbox when the advanced toggle or the board changes; re-apply chip + flyout scale.
  useEffect(() => {
    const ws = workspaceRef.current;
    const host = hostRef.current;
    if (!ws || !host) return;
    setPinBoard(board?.pins ?? null);
    ws.updateToolbox(buildToolbox(showAdvanced, board));
    applyBoardWarnings(ws.getAllBlocks(false), board);
    // Pin pickers: relabel and re-check against the new board's pins.
    for (const b of ws.getAllBlocks(false)) {
      const f = b.getField("PIN");
      if (!(f instanceof FieldPin)) continue;
      f.forceRerender();
      (b as unknown as { onchange?: (e: unknown) => void }).onchange?.call(b, null);
    }
    queueMicrotask(() => {
      // Reset the flag so new rows get chip styling.
      host.querySelectorAll<HTMLElement>(".blocklyToolboxCategory[data-category-color]").forEach((r) => delete r.dataset.categoryColor);
      styleToolboxCategories(host);
      applyFlyoutScale(ws, scaleRef.current);
    });
  }, [showAdvanced, board]);

  // Apply flyout block scale when setting changes.
  useEffect(() => {
    const ws = workspaceRef.current;
    if (!ws) return;
    applyFlyoutScale(ws, toolboxBlockScale);
  }, [toolboxBlockScale]);

  return (
    <div style={{ position: "relative", width: "100%", height: "100%" }}>
      <div ref={hostRef} style={{ width: "100%", height: "100%" }} />
      {corner && (
        // Above the horizontal scrollbar; the flyout (higher z-index) still covers it.
        <div style={{ position: "absolute", left: toolboxWidth + 10, bottom: 18, zIndex: 10, maxWidth: `calc(100% - ${toolboxWidth + 20}px)` }}>
          {corner}
        </div>
      )}
    </div>
  );
}
