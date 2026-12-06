import "i18next";
import type { en } from "./locales/en";

// Type-checked keys and interpolation values for t() / <Trans>.
declare module "i18next" {
  interface CustomTypeOptions {
    defaultNS: "translation";
    resources: { translation: typeof en };
    returnNull: false;
  }
}
