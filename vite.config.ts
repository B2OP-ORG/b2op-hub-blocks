import { defineConfig, type Plugin } from 'vite'
import react from '@vitejs/plugin-react'
import { readdirSync, readFileSync } from 'node:fs'
import path from 'node:path'
import { pyrightAssets } from './scripts/vite-pyright.ts'

/**
 * `virtual:examples` — sorted list of file paths under public/examples/
 * (relative, POSIX). Contents are fetched at runtime from the public folder.
 */
function examplesList(): Plugin {
  const id = 'virtual:examples'
  const resolved = '\0' + id
  const dir = path.resolve(__dirname, 'public/examples')
  const walk = (d: string, rel = ''): string[] =>
    readdirSync(d, { withFileTypes: true }).flatMap((e) => {
      if (e.name.startsWith('.') || e.name === '__pycache__') return []
      const r = rel ? `${rel}/${e.name}` : e.name
      return e.isDirectory() ? walk(path.join(d, e.name), r) : e.isFile() ? [r] : []
    })
  return {
    name: 'examples-list',
    resolveId: (s) => (s === id ? resolved : undefined),
    load(s) {
      if (s !== resolved) return
      let files: string[] = []
      try { files = walk(dir).sort() } catch { /* no examples folder */ }
      return `export default ${JSON.stringify(files)};`
    },
    configureServer(server) {
      server.watcher.add(dir)
      const refresh = (f: string) => {
        if (!f.startsWith(dir)) return
        const mod = server.moduleGraph.getModuleById(resolved)
        if (mod) server.reloadModule(mod)
      }
      server.watcher.on('add', refresh)
      server.watcher.on('unlink', refresh)
    },
  }
}

const APP_VERSION: string = JSON.parse(readFileSync(path.resolve(__dirname, 'package.json'), 'utf8')).version

/**
 * Emits `version.json` ({ version }) and `loader.html` (deploy/loader.html) into
 * the build. deploy/receive.sh reads the version to install the build under
 * v/<version>/ next to the older ones, and installs the latest version's loader
 * as the site's root index.html.
 */
function versionFile(): Plugin {
  return {
    name: 'version-file',
    apply: 'build',
    generateBundle() {
      this.emitFile({ type: 'asset', fileName: 'version.json', source: JSON.stringify({ version: APP_VERSION }) + '\n' })
      this.emitFile({ type: 'asset', fileName: 'loader.html', source: readFileSync(path.resolve(__dirname, 'deploy/loader.html'), 'utf8') })
    },
  }
}

// https://vite.dev/config/
export default defineConfig({
  // Relative: each build is served from its own v/<version>/ folder (deploy/receive.sh).
  base: './',
  define: {
    __APP_VERSION__: JSON.stringify(APP_VERSION),
  },
  plugins: [react(), examplesList(), pyrightAssets(__dirname), versionFile()],
  worker: {
    format: 'es',
  },
  server: {
    // The C++ app's sources, submodules and build folders: many files, none of them ours.
    watch: { ignored: [path.resolve(__dirname, 'desktop') + '/**'] },
  },
})
