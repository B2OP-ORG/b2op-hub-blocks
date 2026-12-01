// Device drivers. Importing this module registers the built-in drivers.

import { registerDriver } from "./registry";
import { b2opHubDriver } from "./b2opHub";

registerDriver(b2opHubDriver);

export * from "./types";
export * from "./registry";
export { deviceKey, displayLabel } from "./identity";
export { b2opHubDriver, isB2opHandle, latestB2opFirmware, B2OP_DRIVER_ID, type B2opHubHandle } from "./b2opHub";
