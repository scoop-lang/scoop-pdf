// The worker owns one mounted Scoop application. No Wasm pointer leaves a call.
#include <emscripten.h>
#include <stdint.h>

typedef int (*Dispatch)(void *, int);
typedef int (*Retire)(void *);

EM_JS(void, bind_viewer, (Dispatch call, void *ctx, Retire release, void *owner), {
    const events = Module["scoopWindow"];
    const port = globalThis["pdfViewerPort"];
    port.dispatch = kind => events.deliver(() => wasmTable.get(call)(ctx, kind));
    events.detach = () => { port.dispatch = null; };
    events.retire = () => wasmTable.get(release)(owner);
});

void viewer_bind(Dispatch call, void *ctx, Retire release, void *owner) {
    bind_viewer(call, ctx, release, owner);
}

EM_JS(double, read_parameter, (int index), {
    return globalThis["pdfViewerPort"].input.args[index];
});

double viewer_parameter(int index) { return read_parameter(index); }

EM_JS(int, read_buffer, (int text, uint8_t *out, int capacity), {
    const port = globalThis["pdfViewerPort"];
    const data = text ? port.text : port.input.data;
    if (out && capacity === data.length) HEAPU8.set(data, out);
    return data.length;
});

int viewer_read(int text, uint8_t *out, int capacity) { return read_buffer(text, out, capacity); }

EM_JS(void, page_info, (double width, double height, int pages, int extract, int copy), {
    Object.assign(globalThis["pdfViewerPort"].output, { width, height, pages, extract, copy });
});

void viewer_info(double width, double height, int pages, int extract, int copy) {
    page_info(width, height, pages, extract, copy);
}

EM_JS(void, write_image, (int width, int height, const uint8_t *bgra), {
    const result = globalThis["pdfViewerPort"].output;
    const pixels = new Uint8ClampedArray(width * height * 4);
    pixels.set(HEAPU8.subarray(bgra, bgra + pixels.length));
    for (let i = 0; i < pixels.length; i += 4) {
        const blue = pixels[i];
        pixels[i] = pixels[i + 2];
        pixels[i + 2] = blue;
    }
    Object.assign(result, { pixels, columns: width, rows: height });
});

void viewer_image(int width, int height, const uint8_t *bgra) { write_image(width, height, bgra); }

EM_JS(void, write_string, (int page, int depth, const uint8_t *p, int length), {
    const port = globalThis["pdfViewerPort"];
    const value = port.decoder.decode(HEAPU8.subarray(p, p + length));
    if (depth < 0) port.output.text = value;
    else port.output.outline.push({ page, depth, title: value });
});

void viewer_string(int page, int depth, const uint8_t *p, int length) {
    write_string(page, depth, p, length);
}

EM_JS(void, write_quad, (int page, int group, double a, double b, double c, double d,
                         double e, double f, double g, double h), {
    globalThis["pdfViewerPort"].output.quads.push({ page, group, points: [a, b, c, d, e, f, g, h] });
});

void viewer_quad(int page, int group, double a, double b, double c, double d,
                 double e, double f, double g, double h) {
    write_quad(page, group, a, b, c, d, e, f, g, h);
}

EM_JS(void, write_result, (int value), {
    globalThis["pdfViewerPort"].output.value = value;
});

void viewer_result(int value) { write_result(value); }
