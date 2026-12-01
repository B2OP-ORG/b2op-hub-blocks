import { ChevronDown } from "lucide-react";
import styles from "./Select.module.css";

export interface SelectProps extends Omit<React.SelectHTMLAttributes<HTMLSelectElement>, "onChange"> {
  onChange: (value: string) => void;
  /** Fill the available width (flex / grid cell). */
  grow?: boolean;
  /** Danger border (e.g. the current value is invalid). */
  warn?: boolean;
}

/** Styled dropdown: the app's input look, a chevron, hover / focus states. Children are <option>s. */
export function Select({ onChange, grow, warn, className, children, ...rest }: SelectProps) {
  return (
    <span className={[styles.wrap, grow && styles.grow].filter(Boolean).join(" ")}>
      <select
        className={[styles.select, warn && styles.warn, className].filter(Boolean).join(" ")}
        onChange={(e) => onChange(e.target.value)}
        {...rest}
      >
        {children}
      </select>
      <span className={styles.chevron}><ChevronDown size={13} /></span>
    </span>
  );
}
