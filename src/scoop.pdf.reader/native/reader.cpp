#include "backend.h"
#include <algorithm>
#include <climits>
#include <cstdio>
#include <memory>
#include <new>
#if defined(_WIN32)
#include <share.h>
#endif

namespace {
struct Document {
    std::unique_ptr<unsigned char[]> input;
    std::FILE* file = nullptr;
    FileAccess access{};
    Handle handle = nullptr;
    bool inputFailed = false;
    ~Document() {
        if (handle) {
            std::lock_guard<std::mutex> lock(gate);
            api.FPDF_CloseDocument(handle);
        }
        if (file) std::fclose(file);
    }
};

struct Page {
    Handle page;
    explicit Page(Document* doc, int index) : page(api.FPDF_LoadPage(doc->handle, index)) {}
    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;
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
// Keep only two neighbouring batches. The bridge owns the page and text page
// until the managed projection releases this cursor, including on cancellation.
struct Text {
    Page owner;
    Handle handle;
    int64_t count = -1;
    static constexpr int batchSize = 256;
    struct Batch {
        int64_t first = -1;
        Character chars[batchSize];
    } cache[2];

    Text(Document* doc, int index) :
        owner(doc, index), handle(owner.page ? api.FPDFText_LoadPage(owner.page) : nullptr) {}
    ~Text() { if (handle) api.FPDFText_ClosePage(handle); }

    Character read(int i) const {
        Character c{};
        c.code = static_cast<int32_t>(api.FPDFText_GetUnicode(handle, i));
        const int generated = api.FPDFText_IsGenerated(handle, i);
        const int mapping = api.FPDFText_HasUnicodeMapError(handle, i);
        if (generated < 0 || mapping < 0) c.flags |= 32;
        if (generated == 1) c.flags |= 1;
        if (mapping == 1) c.flags |= 2;
        auto& b = c.bounds;
        if (api.FPDFText_GetCharBox(handle, i, &b.left, &b.right, &b.bottom, &b.top))
            c.flags |= 4;
        if (api.FPDFText_GetMatrix(handle, i, &c.basis)) {
            c.flags |= 8;
            double x, y;
            if (api.FPDFText_GetCharOrigin(handle, i, &x, &y)) {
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
    if (offset > doc->access.length || count > doc->access.length - offset) return 0;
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
    openError = -1;
    if (!api.ensure(openError)) return nullptr;
    doc->handle = doc->file
        ? api.FPDF_LoadCustomDocument(&doc->access, key)
        : api.FPDF_LoadMemDocument64(doc->input.get(), size, key);
    if (doc->inputFailed) {
        openError = -6;
        return nullptr;
    }
    if (!doc->handle) {
        openError = static_cast<int32_t>(api.FPDF_GetLastError());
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
bool scoop_pdf_input_failed(Document* doc) { return doc->inputFailed; }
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
                      Matrix transform, bool annotations, int32_t stride, void* dest, int64_t size) {
    if (width <= 0 || height <= 0 || width > INT32_MAX / 4 ||
        stride < width * 4 || (stride & 3) || static_cast<int64_t>(stride) * height != size) return false;
    std::memset(dest, 255, static_cast<size_t>(size));
    {
        std::lock_guard<std::mutex> lock(gate);
        Page p(doc, index);
        if (!p.page) return false;
        Handle bitmap = api.FPDFBitmap_CreateEx(width, height, 4, dest, stride);
        if (!bitmap) return false;
        const Rect clip{0, 0, static_cast<float>(width), static_cast<float>(height)};
        api.FPDF_RenderPageBitmapWithMatrix(bitmap, p.page, &transform, &clip, annotations ? 1 : 0);
        api.FPDFBitmap_Destroy(bitmap);
    }
    auto* pixels = static_cast<uint8_t*>(dest);
    for (int y = 0; y < height; ++y) {
        auto* row = pixels + static_cast<int64_t>(stride) * y;
        for (int x = 3; x < width * 4; x += 4) row[x] = 255;
        std::memset(row + width * 4, 0, static_cast<size_t>(stride - width * 4));
    }
    return true;
}

Text* scoop_pdf_text(Document* doc, int32_t index, int64_t limit) {
    std::lock_guard<std::mutex> lock(gate);
    auto result = std::unique_ptr<Text>(new (std::nothrow) Text(doc, index));
    if (!result || !result->handle) return nullptr;
    const int n = api.FPDFText_CountChars(result->handle);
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
