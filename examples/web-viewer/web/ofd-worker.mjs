import { convert } from "./convert.mjs";

self.onmessage = async ({ data }) => {
  try {
    const url = new URL("./engine.web/NotoSansCJKsc-Regular.otf", import.meta.url);
    const response = await fetch(url);
    if (!response.ok) throw new Error("Cannot load CJK font");
    const font = new Uint8Array(await response.arrayBuffer());
    const result = await convert(data, font);
    self.postMessage(result, result.data ? [result.data.buffer] : []);
  } catch {
    self.postMessage({ error: "runtime" });
  } finally {
    self.close();
  }
};
