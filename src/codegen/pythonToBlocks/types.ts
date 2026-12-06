export interface BlockSpec {
  type: string;
  fields?: Record<string, unknown>;
  inputs?: Record<string, { block?: BlockSpec; shadow?: BlockSpec }>;
  data?: string;
  extraState?: unknown;
  next?: { block: BlockSpec };
  icons?: { comment?: { text: string; pinned: boolean; height?: number; width?: number } };
}

export interface ButtonHat {
  btn: string;
  /** Hat block data: JSON `{ name, locals }` (source function name and local variables). */
  data?: string;
  chain: BlockSpec | undefined;
}

export interface SceneHat {
  /** `module.widget` reference. */
  widget: string;
  /** Hat block data: JSON `{ name, locals }` (source function name and local variables). */
  data?: string;
  chain: BlockSpec | undefined;
}

export interface NetHat {
  /** Message name. */
  msg: string;
  /** Hat block data: JSON `{ name, locals }` (source function name and local variables). */
  data?: string;
  chain: BlockSpec | undefined;
}

export interface Translation {
  main: BlockSpec | undefined;
  /** `repeat forever` hat (its body chain may be empty), when the code ends in one. */
  forever?: { chain: BlockSpec | undefined };
  buttonHats: ButtonHat[];
  sceneHats: SceneHat[];
  netHats: NetHat[];
  /** Procedure definition blocks (top-level). */
  procedures: BlockSpec[];
  variables: { name: string; id: string; type?: string }[];
}
