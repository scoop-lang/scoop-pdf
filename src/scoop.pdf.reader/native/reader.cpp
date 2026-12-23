#include "backend.h"
#include <cmath>
#include <memory>
#include <new>

namespace {
struct Document {
    std::unique_ptr<unsigned char[]> input;
    Handle handle = nullptr;
    ~Document() { if (handle) api.FPDF_CloseDocument(handle); }
};

struct Page {
    Handle page;
    explicit Page(Document* doc, int index) : page(api.FPDF_LoadPage(doc->handle, index)) {}
    ~Page() { if (page) api.FPDF_ClosePage(page); }
};

struct Box { double left, bottom, right, top; };
Box box(Rect rect) { return {rect.left, rect.bottom, rect.right, rect.top}; }
struct PageInfo {
    double width, height;
    Box effective, media, crop;
    int32_t rotation, available;
};
struct Character {
    Box bounds;
    Matrix basis;
    int32_t code, flags;
};
struct Text {
    std::unique_ptr<Character[]> chars;
    int64_t count = -1;
};

thread_local int32_t openError;
}

extern "C" {
Document* scoop_pdf_open(const void* data, int64_t size, const char* password, int64_t length) {
    std::lock_guard<std::mutex> lock(gate);
    openError = -1;
    try {
        if (!api.ensure(openError)) return nullptr;
        openError = -2;
        auto doc = std::make_unique<Document>();
        doc->input.reset(new unsigned char[static_cast<size_t>(size)]);
        std::memcpy(doc->input.get(), data, static_cast<size_t>(size));
        const std::string pass(length ? password : "", static_cast<size_t>(length));
        doc->handle = api.FPDF_LoadMemDocument64(
            doc->input.get(), static_cast<size_t>(size), pass.empty() ? nullptr : pass.c_str());
        if (!doc->handle) {
            openError = static_cast<int32_t>(api.FPDF_GetLastError());
            return nullptr;
        }
        return doc.release();
    } catch (...) {
        return nullptr;
    }
}

int32_t scoop_pdf_open_error() { return openError; }
void scoop_pdf_close(Document* doc) {
    std::lock_guard<std::mutex> lock(gate);
    delete doc;
}
int32_t scoop_pdf_page_count(Document* doc) {
    std::lock_guard<std::mutex> lock(gate);
    return api.FPDF_GetPageCount(doc->handle);
}

int64_t scoop_pdf_permissions(Document* doc) {
    std::lock_guard<std::mutex> lock(gate);
    return static_cast<int64_t>(api.FPDF_GetDocPermissions(doc->handle));
}

int64_t scoop_pdf_metadata(Document* doc, int32_t field, void* buffer, int64_t length) {
    const char* tags[] = {"Title", "Author", "Subject", "Keywords", "Creator"};
    if (field < 0 || field >= 5 || length > 0x7fffffff) return -1;
    std::lock_guard<std::mutex> lock(gate);
    return static_cast<int64_t>(api.FPDF_GetMetaText(doc->handle, tags[field],
        length ? buffer : nullptr, static_cast<unsigned long>(length)));
}

PageInfo scoop_pdf_page_info(Document* doc, int32_t index) {
    std::lock_guard<std::mutex> lock(gate);
    Page p(doc, index);
    PageInfo info{};
    Rect r{};
    if (!p.page || !api.FPDF_GetPageBoundingBox(p.page, &r)) return info;
    info.effective = box(r);
    info.width = api.FPDF_GetPageWidthF(p.page);
    info.height = api.FPDF_GetPageHeightF(p.page);
    info.rotation = api.FPDFPage_GetRotation(p.page);
    if (api.FPDFPage_GetMediaBox(p.page, &r.left, &r.bottom, &r.right, &r.top)) {
        info.media = box(r);
        info.available |= 1;
    }
    if (api.FPDFPage_GetCropBox(p.page, &r.left, &r.bottom, &r.right, &r.top)) {
        info.crop = box(r);
        info.available |= 2;
    }
    return info;
}

// The initial transform of RenderPageBitmapWithMatrix includes the intrinsic
// crop and page rotation. Only apply display rotation, scale and tile offset.
bool scoop_pdf_render(Document* doc, int32_t index, int32_t width, int32_t height,
                      Matrix transform, bool annotations, void* dest, int64_t size) {
    if (width <= 0 || height <= 0 || width > INT32_MAX / 4 ||
        static_cast<int64_t>(width) * 4 * height != size) return false;
    std::lock_guard<std::mutex> lock(gate);
    Page p(doc, index);
    if (!p.page) return false;
    Handle bitmap = api.FPDFBitmap_CreateEx(width, height, 4, dest, width * 4);
    if (!bitmap) return false;
    std::memset(dest, 255, static_cast<size_t>(size));
    const Rect clip{0, 0, static_cast<float>(width), static_cast<float>(height)};
    api.FPDF_RenderPageBitmapWithMatrix(bitmap, p.page, &transform, &clip, annotations ? 1 : 0);
    api.FPDFBitmap_Destroy(bitmap);
    auto* pixels = static_cast<uint8_t*>(dest);
    for (int64_t i = 3; i < size; i += 4) pixels[i] = 255;
    return true;
}

Text* scoop_pdf_text(Document* doc, int32_t index, int64_t limit) {
    std::lock_guard<std::mutex> lock(gate);
    Page p(doc, index);
    if (!p.page) return nullptr;
    Handle text = api.FPDFText_LoadPage(p.page);
    if (!text) return nullptr;
    auto result = std::unique_ptr<Text>(new (std::nothrow) Text());
    const int n = api.FPDFText_CountChars(text);
    if (result && n >= 0 && n <= limit) {
        result->chars.reset(new (std::nothrow) Character[n]);
        if (result->chars) {
            result->count = n;
            for (int i = 0; i < n; ++i) {
                auto& c = result->chars[i];
                c = {};
                c.code = static_cast<int32_t>(api.FPDFText_GetUnicode(text, i));
                if (api.FPDFText_IsGenerated(text, i) == 1) c.flags |= 1;
                if (api.FPDFText_HasUnicodeMapError(text, i) == 1) c.flags |= 2;
                auto& b = c.bounds;
                if (api.FPDFText_GetCharBox(text, i, &b.left, &b.right, &b.bottom, &b.top))
                    c.flags |= 4;
                if (api.FPDFText_GetMatrix(text, i, &c.basis)) {
                    c.flags |= 8;
                    double x, y;
                    if (api.FPDFText_GetCharOrigin(text, i, &x, &y)) {
                        c.basis.e = static_cast<float>(x);
                        c.basis.f = static_cast<float>(y);
                        c.flags |= 16;
                    }
                }
            }
        }
    } else if (result && n > limit) {
        result->count = -2;
    }
    api.FPDFText_ClosePage(text);
    return result.release();
}
int64_t scoop_pdf_char_count(Text* text) { return text->count; }
Character scoop_pdf_character(Text* text, int64_t index) { return text->chars[index]; }
void scoop_pdf_drop_text(Text* text) { delete text; }
}
