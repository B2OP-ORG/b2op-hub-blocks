import { describe, expect, it } from "vitest";
import { MockTransport } from "../src/device/sim/mockHub";
import { DeviceClient } from "../src/device/deviceClient";
import { UploadError } from "../src/device/protocol/paths";

async function makeClient(opts?: Parameters<typeof MockTransport>[0]) {
  const transport = new MockTransport(opts);
  const client = new DeviceClient(transport);
  await client.connect();
  return { transport, client };
}

describe("MockTransport + DeviceClient (HubProtocol)", () => {
  it("connects and pings", async () => {
    const { client } = await makeClient();
    await client.disconnect();
  });

  it("run() uploads temp file, triggers RUN, streams stdout", async () => {
    const { transport, client } = await makeClient();
    transport.setNextStdout("hello\n");
    const res = await client.run("print('hello')");
    expect(res.stdout).toBe("hello\n");
    expect(transport.files["/sd/__web_run.py"]).toBeDefined();
    await client.disconnect();
  });

  it("upload() records file in mock FS", async () => {
    const { transport, client } = await makeClient();
    const bytes = new TextEncoder().encode("print('uploaded')\n");
    await client.upload("/sd/foo.py", bytes, {
      policy: { allowRoot: false },
      autoRun: false,
    });
    expect(transport.files["/sd/foo.py"].length).toBe(bytes.length);
    await client.disconnect();
  });

  it("rejects root paths client-side unless allowed", async () => {
    const { client, transport } = await makeClient();
    const bytes = new TextEncoder().encode("x");
    await expect(
      client.upload("/main.py", bytes, { policy: { allowRoot: false }, autoRun: false }),
    ).rejects.toThrow(UploadError);
    await client.upload("/main.py", bytes, { policy: { allowRoot: true }, autoRun: false });
    expect(transport.files["/main.py"].length).toBe(1);
    await client.disconnect();
  });

  it("readFile() returns uploaded contents", async () => {
    const { client } = await makeClient();
    const bytes = new TextEncoder().encode("data\n");
    await client.upload("/sd/x.py", bytes, { policy: { allowRoot: false }, autoRun: false });
    const back = await client.readFile("/sd/x.py");
    expect(back).toBe("data\n");
    await client.disconnect();
  });
});

describe("device identity (protocol 1.3)", () => {
  it("connect reports name + chip id through onBoardInfo and getters", async () => {
    const transport = new MockTransport({ name: "Rex", chipId: "0011223344AA" });
    const infos: unknown[] = [];
    const client = new DeviceClient(transport, { onBoardInfo: (i) => infos.push(i) });
    await client.connect();
    expect(client.deviceName).toBe("Rex");
    expect(client.chipId).toBe("0011223344AA");
    expect(infos[0]).toMatchObject({ boardName: "MockHub", deviceName: "Rex", chipId: "0011223344AA", protocolVersion: 0x01030000 });
    expect(transport.info.id).toBe("mock:0011223344AA");
    await client.disconnect();
  });

  it("setName() renames the hub, trims, and the next HELLO reports it", async () => {
    const { transport, client } = await makeClient({ name: "Rex" });
    expect(await client.setName("  Bolt ")).toBe("Bolt");
    expect(client.deviceName).toBe("Bolt");
    expect(transport.identity.deviceName).toBe("Bolt");
    await client.disconnect();
  });

  it("setName('') goes back to the hub's default name", async () => {
    const { client } = await makeClient({ name: "Rex", chipId: "00112233BEEF" });
    expect(await client.setName("")).toBe("MockHub BEEF");
    await client.disconnect();
  });

  it("setName() rejects names over 29 bytes before sending", async () => {
    const { client } = await makeClient();
    await expect(client.setName("x".repeat(30))).rejects.toThrow(/too long/);
    await expect(client.setName("é".repeat(15))).rejects.toThrow(/too long/); // 30 bytes
    await client.disconnect();
  });

  it("setName() is blocked on hubs older than 1.3", async () => {
    const { client } = await makeClient({ protoVer: 0x01020000 });
    await expect(client.setName("Rex")).rejects.toThrow(/HUB_SET_NAME is not supported/);
    await client.disconnect();
  });
});
