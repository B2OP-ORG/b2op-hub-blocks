import { Loader2 } from "lucide-react";
import styles from "./Spinner.module.css";
import { t } from "../../i18n";

/** Rotating progress indicator for work in flight. `label` is for screen readers. */
export function Spinner({ size = 13, color, label = t("components.working") }: { size?: number; color?: string; label?: string }) {
  return (
    <span className={styles.spinner} role="status" aria-label={label} style={{ color }}>
      <Loader2 size={size} />
    </span>
  );
}
