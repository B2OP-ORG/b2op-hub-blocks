// Connecting to devices: what went wrong (protocol diagnostics stay English).
export const deviceErrors = {
  noHello: "The device did not answer the hello request ({{error}}). Is it a B2OP hub with current firmware? Try reconnecting or updating its firmware.",
  noBoardCaps: "The device's hello did not include its board features and pins. Please update the hub firmware.",
  noDriver: "No device driver supports {{kind}} connections",
  unsupported: "Unsupported device: {{name}}",
  serialDevice: "Serial device",
  noWebBluetooth: "Web Bluetooth unsupported in this browser",
  noAdapter: "No Bluetooth adapter available",
  nameTooLong: "Name too long (max {{max}} bytes)",
} as const;
