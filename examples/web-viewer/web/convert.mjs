// Imported by the one-shot OFD worker and the release check only.
import run from "./ofd.web/app.mjs";

export async function convert(data, font) {
  const port = { data, font };
  globalThis.ofdViewerPort = port;
  try {
    const status = await run();
    if (status === 2) return { error: "limit" };
    if (status !== 0 || !port.output) return { error: "invalid" };
    return port.output;
  } finally {
    delete globalThis.ofdViewerPort;
  }
}
