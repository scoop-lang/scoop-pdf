// This module runs in a dedicated worker or the release smoke check.
import mount from "./engine.web/app.mjs";

const commands = ["open", "measure", "render", "outline", "select", "find", "link"];
const encoder = new TextEncoder();

export async function startEngine() {
  const port = { decoder: new TextDecoder() };
  globalThis.pdfViewerPort = port;
  const app = await mount();
  if (!port.dispatch || !app?.close) throw new Error("PDF engine did not mount");

  function run(input) {
    const kind = commands.indexOf(input.kind);
    if (kind < 0 || !port.dispatch) throw new Error("Unknown or closed PDF command");
    const output = { value: 0, text: "", quads: [], outline: [] };
    port.input = input;
    port.output = output;
    port.text = encoder.encode(input.text || "");
    try {
      port.dispatch(kind);
      if (!port.dispatch) throw new Error("PDF engine stopped during dispatch");
      return output;
    } finally {
      port.text.fill(0);
      port.input = port.output = port.text = null;
    }
  }
  return { run, close: app.close, done: app.done };
}
