// In-memory stand-in for File System Access directory / file handles (tests only).

let clock = 1_000;

export class FakeFileHandle {
  readonly kind = "file" as const;
  data = new Uint8Array(0);
  lastModified = ++clock;
  constructor(readonly name: string) {}
  async getFile() {
    const data = this.data;
    return { name: this.name, size: data.length, lastModified: this.lastModified, arrayBuffer: async () => data.slice().buffer };
  }
  async createWritable() {
    const chunks: Uint8Array[] = [];
    return {
      write: async (b: Uint8Array) => { chunks.push(new Uint8Array(b)); },
      close: async () => {
        const n = chunks.reduce((a, c) => a + c.length, 0);
        const out = new Uint8Array(n);
        let o = 0;
        for (const c of chunks) { out.set(c, o); o += c.length; }
        this.data = out;
        this.lastModified = ++clock;
      },
    };
  }
  async isSameEntry(o: unknown) { return o === this; }
}

export class FakeDirHandle {
  readonly kind = "directory" as const;
  children = new Map<string, FakeDirHandle | FakeFileHandle>();
  permission: PermissionState = "granted";
  constructor(readonly name: string) {}
  async *entries(): AsyncGenerator<[string, FakeDirHandle | FakeFileHandle]> { for (const e of [...this.children]) yield e; }
  async *keys(): AsyncGenerator<string> { for (const k of [...this.children.keys()]) yield k; }
  async *values(): AsyncGenerator<FakeDirHandle | FakeFileHandle> { for (const v of [...this.children.values()]) yield v; }
  async getDirectoryHandle(name: string, opts: { create?: boolean } = {}) {
    const h = this.children.get(name);
    if (h instanceof FakeDirHandle) return h;
    if (h || !opts.create) throw Object.assign(new Error(`${name} not found`), { name: "NotFoundError" });
    const d = new FakeDirHandle(name);
    this.children.set(name, d);
    return d;
  }
  async getFileHandle(name: string, opts: { create?: boolean } = {}) {
    const h = this.children.get(name);
    if (h instanceof FakeFileHandle) return h;
    if (h || !opts.create) throw Object.assign(new Error(`${name} not found`), { name: "NotFoundError" });
    const f = new FakeFileHandle(name);
    this.children.set(name, f);
    return f;
  }
  async removeEntry(name: string, opts: { recursive?: boolean } = {}) {
    const h = this.children.get(name);
    if (!h) throw Object.assign(new Error(`${name} not found`), { name: "NotFoundError" });
    if (h instanceof FakeDirHandle && h.children.size && !opts.recursive) throw Object.assign(new Error("not empty"), { name: "InvalidModificationError" });
    this.children.delete(name);
  }
  async isSameEntry(o: unknown) { return o === this; }
  async queryPermission() { return this.permission; }
  async requestPermission() { this.permission = "granted"; return this.permission; }

  // ── Test helpers ──
  /** Write a file at a relative path (creating folders), like an outside editor would. */
  async put(path: string, text: string): Promise<void> {
    const segs = path.split("/");
    const parent = await this.dirAt(segs.slice(0, -1));
    const f = await parent.getFileHandle(segs[segs.length - 1], { create: true });
    const w = await f.createWritable();
    await w.write(new TextEncoder().encode(text));
    await w.close();
  }
  private async dirAt(segs: string[]): Promise<FakeDirHandle> {
    if (segs.length === 0) return this;
    return (await this.getDirectoryHandle(segs[0], { create: true })).dirAt(segs.slice(1));
  }
  /** Text of a file at a relative path, or undefined. */
  read(path: string): string | undefined {
    const segs = path.split("/");
    const self: FakeDirHandle = this as FakeDirHandle;
    let d: FakeDirHandle | undefined = self;
    for (const s of segs.slice(0, -1)) {
      const n: FakeDirHandle | FakeFileHandle | undefined = d?.children.get(s);
      d = n instanceof FakeDirHandle ? n : undefined;
    }
    const f = d?.children.get(segs[segs.length - 1]);
    return f instanceof FakeFileHandle ? new TextDecoder().decode(f.data) : undefined;
  }
  /** Every file path below this folder. */
  paths(prefix = ""): string[] {
    const out: string[] = [];
    for (const [n, h] of this.children) {
      if (h instanceof FakeDirHandle) out.push(...h.paths(prefix + n + "/"));
      else out.push(prefix + n);
    }
    return out.sort();
  }
}

/** The fake typed as a real directory handle. */
export const asDir = (d: FakeDirHandle) => d as unknown as FileSystemDirectoryHandle;
