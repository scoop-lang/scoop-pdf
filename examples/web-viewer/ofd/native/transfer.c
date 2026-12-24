// Each call has a fresh Scoop runtime. Borrow the input arrays until
// resourceBytes has copied them. Only the finished PDF leaves this worker.
#include <emscripten.h>
#include <stdint.h>

EM_JS(void, attach, (), {
    const port = globalThis["ofdViewerPort"];
    const resources = Module["scoopResources"];
    resources.set("input.ofd", port.data);
    resources.set("font.otf", port.font);
});

void ofd_attach(void) { attach(); }

EM_JS(void, deliver, (const uint8_t *bytes, int size, int warnings, int diagnostics), {
    const start = bytes >>> 0;
    globalThis["ofdViewerPort"].output = {
        data: HEAPU8.slice(start, start + size), warnings, diagnostics
    };
});

void ofd_deliver(const uint8_t *bytes, int size, int warnings, int diagnostics) {
    deliver(bytes, size, warnings, diagnostics);
}
