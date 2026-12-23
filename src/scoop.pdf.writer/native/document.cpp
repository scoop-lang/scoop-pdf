#include "include/core/SkAnnotation.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkDocument.h"
#include "include/core/SkStream.h"
#include "include/docs/SkPDFJpegHelpers.h"
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>

namespace {
// Latch the first failure, even if a later SkPDF call ignores the return value.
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
        try {
            if (bytes.write(source, count)) return true;
        } catch (...) {}
        status = 0;
        return false;
    }
    sk_sp<SkData> detach() { return bytes.detachAsData(); }
};

using Node = SkPDF::StructureElementNode;

struct Output {
    explicit Output(size_t limit) : stream(limit) {}
    // Both the stream and the optional tag tree must outlive the document.
    Stream stream;
    std::unique_ptr<Node> tree;
    SkPDF::Metadata config = SkPDF::JPEG::MetadataWithCallbacks();
    sk_sp<SkDocument> document;
    sk_sp<SkData> completed;
    SkCanvas* page = nullptr; // owned by document

    int fail() {
        if (stream.status == 1) stream.status = 0;
        return stream.status;
    }
};
}

extern "C" {
Output* scoop_pdf_writer_create(int64_t limit, double dpi, int32_t quality, int32_t compression,
                                int32_t outline, bool printGradients, bool archivalMetadata) {
    try {
        auto out = std::make_unique<Output>(static_cast<size_t>(limit));
        auto& m = out->config;
        m.fRasterDPI = static_cast<SkScalar>(dpi);
        m.fEncodingQuality = quality;
        m.fCompressionLevel = static_cast<SkPDF::Metadata::CompressionLevel>(compression);
        m.fOutline = static_cast<SkPDF::Metadata::Outline>(outline);
        m.fRasterizeAlphaGradientsForPrinting = printGradients;
        m.fPDFA = archivalMetadata;
        return out.release();
    } catch (...) { return nullptr; }
}

bool scoop_pdf_writer_field(Output* out, int32_t key, const char* data, int64_t size) {
    auto& m = out->config;
    SkString* fields[] = {&m.fTitle, &m.fAuthor, &m.fSubject, &m.fKeywords, &m.fCreator,
                          &m.fProducer, &m.fLang};
    if (key < 0 || key >= 7) return false;
    try {
        fields[key]->set(data, static_cast<size_t>(size));
        return true;
    } catch (...) { return false; }
}

void scoop_pdf_writer_date(Output* out, bool creation, int32_t year, int32_t month,
                           int32_t day, int32_t hour, int32_t minute, int32_t second,
                           int32_t offset) {
    auto& t = creation ? out->config.fCreation : out->config.fModified;
    t.fYear = year;
    t.fMonth = month;
    t.fDay = day;
    // Gregorian weekday, with Sunday at zero (the SkPDF DateTime convention).
    constexpr int offsets[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    const int y = year - (month < 3 ? 1 : 0);
    t.fDayOfWeek = (y + y/4 - y/100 + y/400 + offsets[month-1] + day) % 7;
    t.fHour = hour;
    t.fMinute = minute;
    t.fSecond = second;
    t.fTimeZoneMinutes = offset;
}

// Construct nodes in pre-order. The returned pointer never outlives Output.
Node* scoop_pdf_writer_node(Output* out, Node* parent, int32_t id, const char* role, int64_t n) {
    try {
        auto node = std::make_unique<Node>();
        node->fNodeId = id;
        node->fTypeString.set(role, static_cast<size_t>(n));
        auto* raw = node.get();
        if (parent) parent->fChildVector.push_back(std::move(node));
        else {
            out->tree = std::move(node);
            out->config.fStructureElementTreeRoot = raw;
        }
        return raw;
    } catch (...) { return nullptr; }
}

bool scoop_pdf_writer_node_field(Node* node, bool language, const char* data, int64_t n) {
    try {
        (language ? node->fLang : node->fAlt).set(data, static_cast<size_t>(n));
        return true;
    } catch (...) { return false; }
}

int32_t scoop_pdf_writer_open(Output* out) {
    try {
        out->document = SkPDF::MakeDocument(&out->stream, out->config);
        return out->document ? out->stream.status : out->fail();
    } catch (...) { return out->fail(); }
}

SkCanvas* scoop_pdf_writer_begin(Output* out, double width, double height) {
    try {
        out->page = out->document->beginPage(static_cast<SkScalar>(width), static_cast<SkScalar>(height));
        if (!out->page) out->fail();
        return out->stream.status == 1 ? out->page : nullptr;
    } catch (...) { out->fail(); return nullptr; }
}

int32_t scoop_pdf_writer_status(Output* out) { return out->stream.status; }

int32_t scoop_pdf_writer_mark(Output* out, int32_t id) {
    try {
        if (!out->page) return out->fail();
        SkPDF::SetNodeId(out->page, id);
        return out->stream.status;
    } catch (...) { return out->fail(); }
}

int32_t scoop_pdf_writer_link(Output* out, int32_t kind, const char* text, int64_t size,
                              double x, double y, double width, double height) {
    try {
        if (!out->page) return out->fail();
        const std::string name(text, static_cast<size_t>(size));
        auto data = SkData::MakeWithCString(name.c_str());
        if (!data) return out->fail();
        const auto rect = SkRect::MakeXYWH(x, y, width, height);
        switch (kind) {
            case 0: SkAnnotateRectWithURL(out->page, rect, data.get()); break;
            case 1: SkAnnotateNamedDestination(out->page, SkPoint::Make(x, y), data.get()); break;
            case 2: SkAnnotateLinkToDestination(out->page, rect, data.get()); break;
            default: return out->fail();
        }
        return out->stream.status;
    } catch (...) { return out->fail(); }
}

int32_t scoop_pdf_writer_end(Output* out) {
    out->page = nullptr;
    try {
        out->document->endPage();
        return out->stream.status;
    } catch (...) { return out->fail(); }
}

int64_t scoop_pdf_writer_finish(Output* out) {
    try {
        out->document->close();
        out->document.reset();
        if (out->stream.status != 1) return out->stream.status;
        out->completed = out->stream.detach();
        if (!out->completed || out->completed->size() < 5 ||
            std::memcmp(out->completed->data(), "%PDF-", 5) != 0) return 0;
        return static_cast<int64_t>(out->completed->size());
    } catch (...) { return out->fail(); }
}

bool scoop_pdf_writer_copy(Output* out, int64_t offset, void* dest, int64_t count) {
    if (!out->completed || offset < 0 || count < 0 ||
        count > static_cast<int64_t>(out->completed->size()) - offset) return false;
    std::memcpy(dest, out->completed->bytes() + offset, static_cast<size_t>(count));
    return true;
}

void scoop_pdf_writer_drop(Output* out) {
    if (out->document) {
        try { out->document->abort(); } catch (...) {}
    }
    delete out;
}
}
