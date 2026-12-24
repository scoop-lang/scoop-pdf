export async function sample(format) {
  const [path, name, type] = format === "ofd"
    ? ["./coast.ofd", "近岸潮位观测单.ofd", "application/ofd"]
    : ["./guide.pdf", "潮汐手记.pdf", "application/pdf"];
  const response = await fetch(new URL(path, import.meta.url));
  if (!response.ok) throw new Error("Sample unavailable");
  return new File([await response.blob()], name, { type });
}

export function isOfd(file, data) {
  if (/\.ofd$/i.test(file.name) || ["application/ofd", "application/vnd.ofd"].includes(file.type))
    return true;
  // Some mobile file providers omit both the extension and the media type.
  // OFD is a ZIP package. The converter validates the package and document root.
  return data[0] === 0x50 && data[1] === 0x4b && data[2] === 3 && data[3] === 4;
}

// The active PDF worker remains usable until the new document has opened.
// Termination also releases the converter's separate Wasm heap and font copy.
export async function prepareOfd(data, cancel) {
  const worker = new Worker(new URL("./ofd-worker.mjs", import.meta.url), { type: "module" });
  cancel.hidden = false;
  try {
    return await new Promise(resolve => {
      cancel.onclick = () => resolve({ error: "cancelled" });
      worker.onmessage = event => resolve(event.data);
      worker.onerror = worker.onmessageerror = () => resolve({ error: "runtime" });
      worker.postMessage(data, [data.buffer]);
    });
  } finally {
    worker.terminate();
    cancel.onclick = null;
    cancel.hidden = true;
  }
}
