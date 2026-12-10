#!/usr/bin/env node
// Export data that exists only as TypeScript (translations, block definitions, …) as JSON
// into desktop/data/generated/. The C++ build must not need Node.js, so the result is
// committed.
//
// Usage:
//   npm run export-desktop              write the files
//   npm run export-desktop -- --check   only compare; fails when a file is out of date (CI)
//
// `npm version` runs the export as well, because version.json changes with every bump.

import { promises as fs } from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { createServer } from "vite";

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const DEST = path.join(REPO_ROOT, "desktop/data/generated");

/**
 * One entry per data set. `data` gets a loader for web modules (path from the repo root) and
 * returns what goes into the file. The result must depend on the sources only: no
 * timestamps, no random order.
 *
 * @type {{ file: string, data: (load: (module: string) => Promise<any>) => Promise<unknown> }[]}
 */
export const exporters = [
  {
    file: "version.json",
    data: async (load) => ({ version: (await load("/src/version/versions.ts")).APP_VERSION }),
  },
];

/** File contents by name, in the order of `list`. */
export async function buildFiles(list = exporters, root = REPO_ROOT) {
  const server = await createServer({
    root,
    configFile: path.join(root, "vite.config.ts"),
    logLevel: "error",
    appType: "custom",
    server: { middlewareMode: true, hmr: false, ws: false, watch: null },
    optimizeDeps: { noDiscovery: true, include: [] },
  });
  try {
    const files = new Map();
    for (const { file, data } of list) {
      files.set(file, JSON.stringify(await data((module) => server.ssrLoadModule(module)), null, 2) + "\n");
    }
    return files;
  } finally {
    await server.close();
  }
}

/** Every file below `dir`, "/"-joined and sorted. A missing folder is empty. */
async function listFiles(dir) {
  const entries = await fs.readdir(dir, { recursive: true, withFileTypes: true }).catch((e) => {
    if (e.code === "ENOENT") return [];
    throw e;
  });
  return entries
    .filter((e) => e.isFile())
    .map((e) => path.relative(dir, path.join(e.parentPath, e.name)).split(path.sep).join("/"))
    .sort();
}

/** What differs between `files` and the folder, one line each. */
export async function findDifferences(files, dir = DEST) {
  const existing = new Set(await listFiles(dir));
  const differences = [];
  for (const [name, content] of files) {
    if (!existing.delete(name)) differences.push(`missing: ${name}`);
    else if ((await fs.readFile(path.join(dir, name), "utf8")) !== content) differences.push(`out of date: ${name}`);
  }
  for (const name of existing) differences.push(`not exported any more: ${name}`);
  return differences;
}

/** Makes the folder contain exactly `files`. */
export async function writeFiles(files, dir = DEST) {
  for (const name of await listFiles(dir)) {
    if (!files.has(name)) await fs.rm(path.join(dir, name));
  }
  for (const [name, content] of files) {
    const target = path.join(dir, name);
    await fs.mkdir(path.dirname(target), { recursive: true });
    await fs.writeFile(target, content);
  }
}

async function main(argv) {
  const unknown = argv.filter((a) => a !== "--check");
  if (unknown.length) {
    console.error(`Unknown argument: ${unknown[0]}\nUsage: npm run export-desktop [-- --check]`);
    return 2;
  }
  const files = await buildFiles();
  const differences = await findDifferences(files);
  if (argv.includes("--check")) {
    if (!differences.length) {
      console.log(`desktop/data/generated is up to date (${files.size} files)`);
      return 0;
    }
    console.error(`desktop/data/generated is not up to date:\n  ${differences.join("\n  ")}\nRun: npm run export-desktop`);
    return 1;
  }
  await writeFiles(files);
  console.log(differences.length ? `desktop/data/generated updated:\n  ${differences.join("\n  ")}` : "desktop/data/generated: no changes");
  return 0;
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  process.exitCode = await main(process.argv.slice(2));
}
