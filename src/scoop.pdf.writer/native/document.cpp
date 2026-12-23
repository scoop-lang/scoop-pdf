#include "include/core/SkDocument.h"
#include "include/core/SkStream.h"
#include "include/docs/SkPDFJpegHelpers.h"
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

namespace {
// SkDocument::close() has no result. Latch any short write independently
// and refuse to detach a partial file even if SkPDF ignored that result.
class Stream final : public SkWStream {
    SkDynamicMemoryWStream bytes;
    const size_t limit;
public:
    int status = 1;
    explicit Stream(size_t n) : limit(n) {}

    size_t bytesWritten() const override { return bytes.bytesWritten(); }
    bool write(const void* source, size_t count) override {
        if (status != 1) return false;
        if (count > limit - bytesWritten()) {
            status = -1;
            return false;
        }
        if (!bytes.write(source, count)) {
            status = 0;
            return false;
        }
        return true;
    }
    sk_sp<SkData> detach() { return bytes.detachAsData(); }
};

struct Output {
    explicit Output(size_t limit) : stream(limit) {}
    Stream stream;
    SkPDF::Metadata config = SkPDF::JPEG::MetadataWithCallbacks();
    sk_sp<SkDocument> document;
    sk_sp<SkData> completed;
};
}

extern "C" {
Output* scoop_pdf_writer_create(int64_t limit, double dpi, int32_t quality) {
    auto* output = new (std::nothrow) Output(static_cast<size_t>(limit));
    if (!output) return nullptr;
    output->config.fRasterDPI = static_cast<SkScalar>(dpi);
    output->config.fEncodingQuality = quality;
    return output;
}

void scoop_pdf_writer_field(Output* out, int32_t key, const char* data, int64_t size) {
    auto& m = out->config;
    SkString* fields[] = {&m.fTitle, &m.fAuthor, &m.fSubject, &m.fKeywords, &m.fCreator};
    if (key >= 0 && key < 5) fields[key]->set(data, static_cast<size_t>(size));
}

bool scoop_pdf_writer_open(Output* out) {
    out->document = SkPDF::MakeDocument(&out->stream, out->config);
    return out->document && out->stream.status == 1;
}

SkCanvas* scoop_pdf_writer_begin(Output* out, double width, double height) {
    return out->document->beginPage(static_cast<SkScalar>(width), static_cast<SkScalar>(height));
}

int32_t scoop_pdf_writer_end(Output* out) {
    out->document->endPage();
    return out->stream.status;
}

int64_t scoop_pdf_writer_finish(Output* out) {
    out->document->close();
    out->document.reset();
    if (out->stream.status != 1) return out->stream.status;
    out->completed = out->stream.detach();
    if (!out->completed || out->completed->size() < 5 ||
        std::memcmp(out->completed->data(), "%PDF-", 5) != 0) return 0;
    return static_cast<int64_t>(out->completed->size());
}

bool scoop_pdf_writer_copy(Output* out, void* dest, int64_t size) {
    if (!out->completed || static_cast<int64_t>(out->completed->size()) != size) return false;
    std::memcpy(dest, out->completed->data(), out->completed->size());
    return true;
}

void scoop_pdf_writer_drop(Output* out) {
    if (out->document) out->document->abort();
    delete out;
}
}
