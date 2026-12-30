/**
 * Client for the hub's binary wire protocol, version 1.x.
 *
 * Frame: [0x7E][LEN:varint][SEQ:u8][FLAGS:u8][KIND:u8][PAYLOAD:LEN bytes]
 *
 * Numbers and payloads: ids.ts (generated). The specification is the firmware's
 * docs/source/hub/protocol.rst; how this app uses it: docs/HUB_PROTOCOL.md.
 *
 * USB and BLE are separate device-side sessions. A request is answered only
 * on the link it came from; STDOUT / PROG_START / PROG_END go to both. Each
 * link runs one stream (UPLOAD / READ / CP) at a time; another stream request
 * meanwhile gets ERR "busy" (also RUN / EXEC while the runner is taken), so
 * streams are queued here (see oneAtATime()).
 *
 * The host MUST send ABORT whenever it gives up on a stream locally (cancel,
 * timeout, bad chunk, disconnect), or the device keeps streaming.
 */

export * from "./ids";
export * from "./constants";
export * from "./version";
export * from "./framing";
export * from "./remote";
export * from "./net";
export * from "./live";
export * from "./types";
export * from "./frameParser";
export * from "./payloads";
export * from "./paths";
export * from "./boardCaps";
export { HubProtocolV1, HubProtocolV1 as HubProtocol } from "./hubProtocol";
