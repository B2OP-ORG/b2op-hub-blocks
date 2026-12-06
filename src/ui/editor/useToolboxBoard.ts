import { useMemo, useSyncExternalStore } from "react";
import { useShallow } from "zustand/react/shallow";
import { useApp } from "../../state/store";
import { boardCapsVersion, onBoardCapsChange, type BoardProfile } from "../../device/boards";
import { effectiveBoard, type EffectiveBoard } from "../../device/projectBoard";

/** Profiles of connected devices that run programs (stable while they don't change). */
function useConnectedProfiles(): BoardProfile[] {
  return useApp(useShallow((s) => Object.values(s.devices)
    .filter((d) => d.handle.program && d.handle.profile)
    .map((d) => d.handle.profile!)));
}

/** Board of the active file (file's own → project → sole connected type → B2OP Hub); follows every input. */
export function useToolboxBoard(): EffectiveBoard {
  const mfp = useApp((s) => s.mfp);
  const fileName = useApp((s) => s.mfp.files.find((f) => f.id === s.activeFileId)?.name ?? null);
  const connected = useConnectedProfiles();
  const capsVersion = useSyncExternalStore(onBoardCapsChange, boardCapsVersion);
  return useMemo(
    () => effectiveBoard(mfp, fileName, connected),
    // mfp changes on every edit; only the board settings matter here.
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [mfp.settings.board, mfp.settings.fileBoards, fileName, connected, capsVersion],
  );
}
