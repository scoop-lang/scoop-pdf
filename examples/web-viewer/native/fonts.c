// A worker has one PDFium instance. Supply a fallback for non-embedded
// East Asian fonts without changing PDFium's standard Latin substitutions.
#include <emscripten.h>
#include <string.h>

#include "pdfium/fpdf_sysfontinfo.h"

static const char face_name[] = "Noto Sans CJK SC";

static void *map_font(FPDF_SYSFONTINFO *info, int weight, FPDF_BOOL italic,
                      int charset, int family, const char *name, FPDF_BOOL *exact) {
    if (exact) *exact = 0;
    switch (charset) {
        case FXFONT_GB2312_CHARSET:
        case FXFONT_CHINESEBIG5_CHARSET:
        case FXFONT_SHIFTJIS_CHARSET:
        case FXFONT_HANGEUL_CHARSET:
            return info;
        default:
            return NULL;
    }
}

// PDFium can ask for a whole font (tag 0) or an individual sfnt table.
// Read the verified, single-face OTF resource in place. Only copy the
// requested range, using the current heap view even after memory growth.
EM_JS(unsigned long, font_bytes, (unsigned int tag, unsigned char *out, unsigned long size), {
    const bytes = Module["scoopResources"].get("NotoSansCJKsc-Regular.otf");
    let offset = 0;
    let length = bytes.length;
    if (tag) {
        const font = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
        const end = 12 + 16 * font.getUint16(4);
        let entry = 12;
        while (entry < end && font.getUint32(entry) !== (tag >>> 0)) entry += 16;
        if (entry === end) return 0;
        offset = font.getUint32(entry + 8);
        length = font.getUint32(entry + 12);
        if (offset + length > bytes.length) return 0;
    }
    if (out && size >= length) HEAPU8.set(bytes.subarray(offset, offset + length), out);
    return length;
});

static unsigned long get_data(FPDF_SYSFONTINFO *info, void *handle,
                              unsigned int tag, unsigned char *out, unsigned long size) {
    return font_bytes(tag, out, size);
}

static unsigned long get_name(FPDF_SYSFONTINFO *info, void *handle,
                              char *out, unsigned long size) {
    if (out && size >= sizeof(face_name)) memcpy(out, face_name, sizeof(face_name));
    return sizeof(face_name);
}

void viewer_fonts(void) {
    // Version 2 uses per-request matching. The handle is the static provider
    // itself. It owns no per-face state and lives as long as the worker.
    static FPDF_SYSFONTINFO provider = {
        .version = 2,
        .MapFont = map_font,
        .GetFontData = get_data,
        .GetFaceName = get_name,
    };
    static int registered = 0;
    if (!registered) {
        FPDF_SetSystemFontInfo(&provider);
        registered = 1;
    }
}
