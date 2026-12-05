import { defineConfig } from "vitest/config";
import { fileURLToPath } from "node:url";

export default defineConfig({
  define: { __APP_VERSION__: JSON.stringify("0.0.0-test") },
  resolve: {
    // Virtual modules come from plugins in vite.config.ts, which tests don't load.
    alias: { "virtual:examples": fileURLToPath(new URL("tests/stubs/virtualExamples.ts", import.meta.url)) },
  },
  test: {
    environment: "jsdom",
    setupFiles: ["tests/setup.ts"],
    include: ["tests/**/*.spec.ts", "tests/**/*.spec.tsx"],
  },
});
