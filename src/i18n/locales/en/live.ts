// Live mode: programs run in the browser (Pyodide) and drive the hub.
export const live = {
  noJspiTitle: "Live mode isn't supported by this browser",
  noJspiBody: "Live mode needs WebAssembly JSPI (Chrome or Edge 137 or newer). Turn live mode off to run the program on the hub.",
  noFirmwareTitle: "The hub can't run live programs",
  noFirmwareBody: "{{device}} needs newer firmware (hub protocol 1.7) for live mode. Update its firmware, or turn live mode off to run the program on the hub.",
  failed: "live mode: {{error}}",
} as const;
