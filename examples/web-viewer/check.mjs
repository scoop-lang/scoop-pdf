// Execute the linked Wasm GC program and static PDFium in the published layout.
// No DOM shims or mock PDF engine are involved.
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { resolve } from "node:path";
import { pathToFileURL } from "node:url";

const root = pathToFileURL(resolve(process.argv[2], "index.html"));
const html = await readFile(root, "utf8");
const entry = html.match(/src="(\.\/releases\/[a-f0-9]{24}\/viewer\.mjs)"/);
assert(entry, "Missing versioned entry point");
const base = new URL(".", new URL(entry[1], root));
const { startEngine } = await import(new URL("engine.mjs", base));
const engine = await startEngine();
const run = (kind, args, text) => engine.run({ kind, args, text });

try {
  const data = await readFile(new URL("guide.pdf", base));
  const { pages, width, height, extract, copy } = engine.run({ kind: "open", data });
  assert.deepEqual([pages, width, height, extract, copy], [3, 636, 736, 1, 1]);
  assert.deepEqual(run("outline").outline.map(item => item.page), [0, 1, 2]);
  const { pixels, columns, rows } = run("render", [0, 1]);
  assert.deepEqual([columns, rows, pixels.length], [636, 736, 636 * 736 * 4]);

  // This region contains just the four Chinese title glyphs in an unembedded
  // font. Extraction alone succeeds even when the fallback is missing.
  let ink = 0;
  for (let y = 92; y < 135; y++) {
    for (let x = 45; x < 220; x++) {
      if (pixels[4 * (y * columns + x)] < 100) ink++;
    }
  }
  assert(ink > 800, "Missing CJK fallback in the rendered title");
  const selection = run("select", [0, 220, 113, 0, 44, 113, 0]);
  assert.equal(selection.text, "潮汐手记");
  assert.equal(selection.quads.length, 4);
  assert.equal(run("find", [0], "潮汐手记").value, 1);
  assert.equal(run("find", [0], "tide").value, 1);
  assert.equal(run("link", [0, 488, 690]).value, 1);

  // A failed open must not displace the current document.
  assert(engine.run({ kind: "open", data: new Uint8Array([1, 2, 3]) }).value < 0);
  assert.equal(run("measure", [1]).width, 636);
  assert(run("render", [2, 0.25]).pixels.length > 0);
  console.log("Verified linked PDFium, CJK pixels, navigation, selection, search and failed-open recovery");

  // Convert with the separately linked program, then feed the result through
  // the exact same reader. Text extraction does not prove visible glyphs.
  const { convert } = await import(new URL("convert.mjs", base));
  const font = await readFile(new URL("engine.web/NotoSansCJKsc-Regular.otf", base));
  const input = await readFile(new URL("coast.ofd", base));
  const pdf = await convert(input, font);
  assert.equal(pdf.warnings, 0);
  assert.equal(pdf.diagnostics, 0);
  assert.equal(engine.run({ kind: "open", data: pdf.data }).pages, 1);
  assert.equal(run("find", [0], "近岸潮位观测单").value, 1);
  assert(run("select", [0, 55, 105, 0, 185, 105, 3]).text.includes("近岸潮位观测单"));
  const sheet = run("render", [0, 1]);
  let heading = 0;
  for (let y = 91; y < 119; y++) {
    for (let x = 50; x < 254; x++) {
      if (sheet.pixels[4 * (y * sheet.columns + x)] < 100) heading++;
    }
  }
  assert(heading > 500, "Missing OFD title glyphs");
  assert.equal((await convert(new Uint8Array([1, 2, 3]), font)).error, "invalid");
  assert.equal(run("find", [0], "近岸潮位观测单").value, 1);
  console.log("Verified OFD conversion, rendering, text selection and failure recovery");
} finally {
  engine.close();
  await engine.done;
}
