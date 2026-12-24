#include "reader_state.h"
#include <pdfium/fpdf_doc.h>
#include <pdfium/fpdf_edit.h>
#include <pdfium/fpdf_formfill.h>
#include <pdfium/fpdf_text.h>
#include <pdfium/fpdf_transformpage.h>
#include <cstring>
#include <string>
#include <algorithm>
#include <climits>
#include <cstdio>
#include <memory>
#include <new>
#if defined(_WIN32)
#include <windows.h>
#include <share.h>
#endif

using scoop_pdf::gate;
using scoop_pdf::reader::Document;
using scoop_pdf::reader::Page;

namespace {
struct Box { double left, bottom, right, top; };
Box box(FS_RECTF rect) { return {rect.left, rect.bottom, rect.right, rect.top}; }
struct PageInfo {
    double width, height;
    Box effective, media, crop;
    int32_t rotation, available;
};
struct Character {
    Box bounds;
    FS_MATRIX basis;
    int32_t code, flags;
};
// Keep only two neighbouring batches. The bridge owns the page and text page
// until the managed projection releases this cursor, including on cancellation.
// Visibility here means known non-painting text, not pixel occlusion.
// Keep uncertain color spaces and unknown rendering modes in the projection.
bool nonPainting(FPDF_PAGEOBJECT object) {
    auto transparent = [object](bool stroke) {
        unsigned r, g, b, a;
        auto query = stroke ? FPDFPageObj_GetStrokeColor : FPDFPageObj_GetFillColor;
        return query(object, &r, &g, &b, &a) && a == 0;
    };
    switch (FPDFTextObj_GetTextRenderMode(object)) {
        case FPDF_TEXTRENDERMODE_INVISIBLE:
        case FPDF_TEXTRENDERMODE_CLIP:
            return true;
        case FPDF_TEXTRENDERMODE_FILL:
        case FPDF_TEXTRENDERMODE_FILL_CLIP:
            return transparent(false);
        case FPDF_TEXTRENDERMODE_STROKE:
        case FPDF_TEXTRENDERMODE_STROKE_CLIP:
            return transparent(true);
        case FPDF_TEXTRENDERMODE_FILL_STROKE:
        case FPDF_TEXTRENDERMODE_FILL_STROKE_CLIP:
            return transparent(false) && transparent(true);
        default:
            return false;
    }
}

struct Text {
    Page owner;
    FPDF_TEXTPAGE handle;
    int64_t count = -1;
    static constexpr int batchSize = 256;
    struct Batch {
        int64_t first = -1;
        Character chars[batchSize];
    } cache[2];

    Text(Document* doc, int index) :
        owner(doc, index), handle(owner.page ? FPDFText_LoadPage(owner.page) : nullptr) {}
    ~Text() { if (handle) FPDFText_ClosePage(handle); }

    FPDF_PAGEOBJECT lastObject = nullptr;  // borrowed from handle
    bool hidden = false;

    Character read(int i) {
        Character c{};
        c.code = static_cast<int32_t>(FPDFText_GetUnicode(handle, i));
        const int generated = FPDFText_IsGenerated(handle, i);
        const int mapping = FPDFText_HasUnicodeMapError(handle, i);
        if (generated < 0 || mapping < 0) c.flags |= 32;
        if (generated == 1) c.flags |= 1;
        if (mapping == 1) c.flags |= 2;
        if (!generated) {
            auto object = FPDFText_GetTextObject(handle, i);
            if (object != lastObject) {
                lastObject = object;
                hidden = object && nonPainting(object);
            }
            if (hidden) c.flags |= 64;
        }
        auto& b = c.bounds;
        if (FPDFText_GetCharBox(handle, i, &b.left, &b.right, &b.bottom, &b.top))
            c.flags |= 4;
        if (FPDFText_GetMatrix(handle, i, &c.basis)) {
            c.flags |= 8;
            double x, y;
            if (FPDFText_GetCharOrigin(handle, i, &x, &y)) {
                c.basis.e = static_cast<float>(x);
                c.basis.f = static_cast<float>(y);
                c.flags |= 16;
            }
        }
        return c;
    }

    Character get(int64_t index) {
        if (index < 0 || index >= count) return {};
        const int64_t first = index - index % batchSize;
        auto& batch = cache[(index / batchSize) % 2];
        if (batch.first != first) {
            std::lock_guard<std::mutex> lock(gate);
            const auto end = std::min(first + batchSize, count);
            for (int64_t i = first; i < end; ++i) batch.chars[i-first] = read(static_cast<int>(i));
            batch.first = first;
        }
        return batch.chars[index - first];
    }
};

std::FILE* openFile(const char* path) {
#if defined(_WIN32)
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, nullptr, 0);
    if (n <= 0) return nullptr;
    std::wstring wide(static_cast<size_t>(n), 0);
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, &wide[0], n)) return nullptr;
    // Keep the descriptor read-only without denying other handles access.
    return _wfsopen(wide.c_str(), L"rb", _SH_DENYNO);
#else
    return std::fopen(path, "rb");
#endif
}

int readBlock(void* user, unsigned long offset, unsigned char* out, unsigned long count) {
    auto* doc = static_cast<Document*>(user);
    // A tolerant parser may recover from a failed read and return partial
    // content. Keep the first error visible to the owner until close.
    if (doc->inputFailed) return 0;
    doc->inputFailed = true;
    if (offset > doc->access.m_FileLen || count > doc->access.m_FileLen - offset) return 0;
#if defined(_WIN32)
    if (_fseeki64(doc->file, offset, SEEK_SET) != 0) return 0;
#else
    if (fseeko(doc->file, static_cast<off_t>(offset), SEEK_SET) != 0) return 0;
#endif
    if (count && std::fread(out, 1, count, doc->file) != count) return 0;
    doc->inputFailed = false;
    return 1;
}

thread_local int32_t openError;

// Only loader calls need the process-wide gate. Input copies, OS file operations
// and allocation proceed independently on each document's owner thread.
Document* load(std::unique_ptr<Document> doc, size_t size, const char* password, int64_t length) {
    const std::string pass(length ? password : "", static_cast<size_t>(length));
    const char* key = pass.empty() ? nullptr : pass.c_str();
    std::lock_guard<std::mutex> lock(gate);
    scoop_pdf::initialize();
    doc->handle = doc->file
        ? FPDF_LoadCustomDocument(&doc->access, key)
        : FPDF_LoadMemDocument64(doc->input.get(), size, key);
    if (doc->inputFailed) {
        openError = -6;
        return nullptr;
    }
    if (!doc->handle) {
        openError = static_cast<int32_t>(FPDF_GetLastError());
        return nullptr;
    }
    return doc.release();
}
}

extern "C" {
Document* scoop_pdf_open(const void* data, int64_t size, const char* password, int64_t length) {
    openError = -2;
    try {
        auto doc = std::make_unique<Document>();
        doc->input.reset(new unsigned char[static_cast<size_t>(size)]);
        std::memcpy(doc->input.get(), data, static_cast<size_t>(size));
        return load(std::move(doc), static_cast<size_t>(size), password, length);
    } catch (...) { return nullptr; }
}

Document* scoop_pdf_open_file(const char* path, int64_t limit, const char* password,
                              int64_t length) {
    openError = 2;
    try {
        auto doc = std::make_unique<Document>();
        doc->file = openFile(path);
        if (!doc->file) return nullptr;
#if defined(_WIN32)
        if (_fseeki64(doc->file, 0, SEEK_END) != 0) return nullptr;
        const int64_t size = _ftelli64(doc->file);
#else
        if (fseeko(doc->file, 0, SEEK_END) != 0) return nullptr;
        const int64_t size = ftello(doc->file);
#endif
        if (size < 0) return nullptr;
        if (!size) { openError = 3; return nullptr; }
        if (size > limit || static_cast<uint64_t>(size) > ULONG_MAX) {
            openError = -5;
            return nullptr;
        }
        doc->access = {static_cast<unsigned long>(size), readBlock, doc.get()};
        return load(std::move(doc), 0, password, length);
    } catch (const std::bad_alloc&) {
        openError = -2;
        return nullptr;
    } catch (...) { return nullptr; }
}

int32_t scoop_pdf_open_error() { return openError; }
void scoop_pdf_close(Document* doc) {
    delete doc;
}
bool scoop_pdf_input_failed(Document* doc) { return doc->inputFailed || rangeFailure(doc); }
int32_t scoop_pdf_page_count(Document* doc) {
    std::lock_guard<std::mutex> lock(gate);
    return FPDF_GetPageCount(doc->handle);
}

int64_t scoop_pdf_permissions(Document* doc) {
    std::lock_guard<std::mutex> lock(gate);
    return static_cast<int64_t>(FPDF_GetDocPermissions(doc->handle));
}

int32_t scoop_pdf_security_revision(Document* doc) {
    std::lock_guard<std::mutex> lock(gate);
    return FPDF_GetSecurityHandlerRevision(doc->handle);
}

int64_t scoop_pdf_metadata(Document* doc, int32_t field, void* buffer, int64_t length) {
    const char* tags[] = {"Title", "Author", "Subject", "Keywords", "Creator"};
    if (field < 0 || field >= 5 || length > 0x7fffffff) return -1;
    std::lock_guard<std::mutex> lock(gate);
    return static_cast<int64_t>(FPDF_GetMetaText(doc->handle, tags[field],
        length ? buffer : nullptr, static_cast<unsigned long>(length)));
}

PageInfo scoop_pdf_page_info(Document* doc, int32_t index) {
    std::lock_guard<std::mutex> lock(gate);
    Page p(doc, index);
    PageInfo info{};
    FS_RECTF r{};
    if (!p.page || !FPDF_GetPageBoundingBox(p.page, &r)) return info;
    info.effective = box(r);
    info.width = FPDF_GetPageWidthF(p.page);
    info.height = FPDF_GetPageHeightF(p.page);
    info.rotation = FPDFPage_GetRotation(p.page);
    if (FPDFPage_GetMediaBox(p.page, &r.left, &r.bottom, &r.right, &r.top)) {
        info.media = box(r);
        info.available |= 1;
    }
    if (FPDFPage_GetCropBox(p.page, &r.left, &r.bottom, &r.right, &r.top)) {
        info.crop = box(r);
        info.available |= 2;
    }
    return info;
}

// The initial transform of RenderPageBitmapWithMatrix includes the intrinsic
// crop and page rotation. Only apply display rotation, scale and tile offset.
bool scoop_pdf_render(Document* doc, int32_t index, int32_t width, int32_t height,
                      FS_MATRIX transform, bool annotations, bool printing, int32_t stride,
                      void* dest, int64_t size) {
    if (width <= 0 || height <= 0 || width > INT32_MAX / 4 ||
        stride < width * 4 || (stride & 3) || static_cast<int64_t>(stride) * height != size) return false;
    std::memset(dest, 255, static_cast<size_t>(size));
    {
        std::lock_guard<std::mutex> lock(gate);
        Page p(doc, index);
        if (!p.page) return false;
        FPDF_BITMAP bitmap = FPDFBitmap_CreateEx(width, height, 4, dest, stride);
        if (!bitmap) return false;
        const FS_RECTF clip{0, 0, static_cast<float>(width), static_cast<float>(height)};
        int flags = annotations ? FPDF_ANNOT : 0;
        if (printing) flags |= FPDF_PRINTING | FPDF_RENDER_LIMITEDIMAGECACHE;
        FPDF_RenderPageBitmapWithMatrix(bitmap, p.page, &transform, &clip, flags);
        bool ok = !annotations || scoop_pdf::drawWidgets(doc->handle, p.page, bitmap, transform, printing);
        FPDFBitmap_Destroy(bitmap);
        if (!ok) return false;
    }
    auto* pixels = static_cast<uint8_t*>(dest);
    for (int y = 0; y < height; ++y) {
        auto* row = pixels + static_cast<int64_t>(stride) * y;
        for (int x = 3; x < width * 4; x += 4) row[x] = 255;
        std::memset(row + width * 4, 0, static_cast<size_t>(stride - width * 4));
    }
    return true;
}

#if defined(_WIN32)
// 0 requests a bitmap fallback before the first draw. A negative result may
// follow a partial draw and must abort the job, never trigger a second draw.
int32_t scoop_pdf_print_hdc(Document* doc, int32_t index, HDC dc, int32_t x, int32_t y,
                           int32_t width, int32_t height, bool annotations) {
    if (!dc || GetDeviceCaps(dc, TECHNOLOGY) != DT_RASPRINTER) return -1;
    std::lock_guard<std::mutex> lock(gate);
    Page p(doc, index);
    if (!p.page) return -1;
    if (FPDFPage_HasTransparency(p.page) ||
        (annotations && FPDF_GetFormType(doc->handle) != FORMTYPE_NONE)) return 0;
    const int saved = SaveDC(dc);
    if (!saved) return -1;
    const int flags = FPDF_PRINTING | FPDF_RENDER_LIMITEDIMAGECACHE |
                      (annotations ? FPDF_ANNOT : 0);
    const bool drawn = FPDF_RenderPage(dc, p.page, x, y, width, height, 0, flags) != 0;
    return RestoreDC(dc, saved) && drawn ? 1 : -1;
}
#endif

Text* scoop_pdf_text(Document* doc, int32_t index, int64_t limit) {
    std::lock_guard<std::mutex> lock(gate);
    auto result = std::unique_ptr<Text>(new (std::nothrow) Text(doc, index));
    if (!result || !result->handle) return nullptr;
    const int n = FPDFText_CountChars(result->handle);
    result->count = n > limit ? -2 : n;
    return result.release();
}
int64_t scoop_pdf_char_count(Text* text) { return text->count; }
Character scoop_pdf_character(Text* text, int64_t index) { return text->get(index); }
void scoop_pdf_drop_text(Text* text) {
    std::lock_guard<std::mutex> lock(gate);
    delete text;
}
}
