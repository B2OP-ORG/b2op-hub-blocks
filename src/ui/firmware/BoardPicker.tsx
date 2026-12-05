import { Search, X } from "lucide-react";
import { Fragment, useLayoutEffect, useMemo, useRef, useState } from "react";
import { firmwareBoardGroups, searchTokens } from "../../device/firmwareCatalog";
import styles from "./BoardPicker.module.css";
import { t as tr } from "../../i18n";

interface Props {
  /** Selected board name. */
  value: string;
  onChange: (board: string) => void;
}

/** Aliases shown under a board when there is no search. */
const ALIAS_PREVIEW = 4;

/** `text` with the parts matching any search word marked (separators between the word's characters allowed). */
function highlight(text: string, tokens: string[]): React.ReactNode {
  if (!tokens.length) return text;
  const pattern = tokens
    .map((t) => [...t].map((c) => c.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")).join("[^a-z0-9]?"))
    .sort((a, b) => b.length - a.length)
    .join("|");
  const parts = text.split(new RegExp(`(${pattern})`, "gi"));
  return parts.map((p, i) => (i % 2 ? <mark key={i} className={styles.mark}>{p}</mark> : p));
}

/** Searchable board list grouped by category, with each board's aliases under its name. */
export function BoardPicker({ value, onChange }: Props) {
  const [query, setQuery] = useState("");
  const groups = useMemo(() => firmwareBoardGroups(query), [query]);
  const tokens = useMemo(() => searchTokens(query), [query]);
  const visible = useMemo(() => groups.flatMap((g) => g.boards.map((b) => b.board)), [groups]);
  const listRef = useRef<HTMLDivElement>(null);

  // Keep the selected board in view (on open, on keyboard moves, when a search reveals it).
  useLayoutEffect(() => {
    const list = listRef.current;
    const row = list?.querySelector<HTMLElement>("[aria-selected=true]");
    if (!list || !row) return;
    const header = list.querySelector<HTMLElement>(`.${styles.category}`)?.offsetHeight ?? 0;
    const top = row.offsetTop - header;
    const bottom = row.offsetTop + row.offsetHeight;
    if (top < list.scrollTop) list.scrollTop = top;
    else if (bottom > list.scrollTop + list.clientHeight) list.scrollTop = bottom - list.clientHeight;
  }, [value, groups]);

  const onKeyDown = (e: React.KeyboardEvent) => {
    if (!visible.length) return;
    const i = visible.indexOf(value);
    let next: number | null = null;
    if (e.key === "ArrowDown") next = i < 0 ? 0 : Math.min(i + 1, visible.length - 1);
    else if (e.key === "ArrowUp") next = i < 0 ? 0 : Math.max(i - 1, 0);
    else if (e.key === "Home" && e.target === listRef.current) next = 0;
    else if (e.key === "End" && e.target === listRef.current) next = visible.length - 1;
    else if (e.key === "Enter" && i < 0) next = 0;
    if (next === null) return;
    e.preventDefault();
    onChange(visible[next]);
  };

  return (
    <div className={styles.picker}>
      <div className={styles.searchWrap}>
        <Search size={13} className={styles.searchIcon} />
        <input
          type="search"
          className={styles.search}
          placeholder={tr("firmware.searchPlaceholder")}
          aria-label={tr("firmware.search")}
          aria-controls="fw-board-list"
          value={query}
          onChange={(e) => setQuery(e.target.value)}
          onKeyDown={(e) => {
            if (e.key === "Escape" && query) {
              e.preventDefault();
              setQuery("");
            } else onKeyDown(e);
          }}
        />
        {query && (
          <button type="button" className={styles.clear} aria-label={tr("docs.clearSearch")} onClick={() => setQuery("")}>
            <X size={13} />
          </button>
        )}
      </div>
      <div
        id="fw-board-list"
        ref={listRef}
        className={styles.list}
        role="listbox"
        aria-label={tr("rolesDialog.board")}
        tabIndex={0}
        onKeyDown={onKeyDown}
      >
        {groups.map((g) => (
          <Fragment key={g.category}>
            <div className={styles.category} role="presentation">{g.category}</div>
            {g.boards.map((b) => {
              const shown = tokens.length ? b.matchedAliases : b.aliases.slice(0, ALIAS_PREVIEW);
              const more = (tokens.length ? b.matchedAliases : b.aliases).length - shown.length;
              const selected = b.board === value;
              return (
                <div
                  key={b.board}
                  role="option"
                  aria-selected={selected}
                  className={[styles.row, selected && styles.selected].filter(Boolean).join(" ")}
                  onClick={() => onChange(b.board)}
                >
                  <div className={styles.name}>{highlight(b.board, tokens)}</div>
                  {shown.length > 0 && (
                    <div className={styles.aliases}>
                      {shown.map((a, i) => (
                        <Fragment key={a}>
                          {i > 0 && ", "}
                          {highlight(a, tokens)}
                        </Fragment>
                      ))}
                      {more > 0 && <span className={styles.more}> {tr("firmware.more", { count: more })}</span>}
                    </div>
                  )}
                </div>
              );
            })}
          </Fragment>
        ))}
        {!groups.length && <div className={styles.empty}>{tr("firmware.noMatch", { query: query.trim() })}</div>}
      </div>
    </div>
  );
}
