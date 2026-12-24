#include "reader_state.h"

#include <algorithm>
#include <climits>
#include <cstring>
#include <string>
#include <vector>

namespace scoop_pdf::reader {
struct Need { int64_t offset, size; };

// Both interfaces and their backing blocks must outlive the document.
// None of these callbacks performs I/O, allocates, or calls managed code.
struct Ranges : FX_FILEAVAIL, FX_DOWNLOADHINTS {
    const size_t length;
    const size_t block;
    std::vector<std::unique_ptr<unsigned char[]>> blocks;
    Need next{};
    bool probing = false;
    bool missingRead = false;
    size_t firstMissing = 0;

    Ranges(size_t total, size_t unit)
        : FX_FILEAVAIL{1, available}, FX_DOWNLOADHINTS{1, hint}, length(total), block(unit),
          blocks(1 + (total - 1) / unit) {}

    size_t blockSize(size_t index) const { return std::min(block, length - index * block); }

    bool cached(size_t start, size_t size) {
        if (start > length || size > length - start) return false;
        if (!size) return true;
        const size_t last = (start + size - 1) / block;
        for (size_t i = std::max(start / block, firstMissing); i <= last; ++i) {
            if (blocks[i]) continue;
            if (!next.size)
                next = {static_cast<int64_t>(i * block), static_cast<int64_t>(blockSize(i))};
            return false;
        }
        return true;
    }

    static int available(FX_FILEAVAIL* base, size_t offset, size_t size) {
        return static_cast<Ranges*>(base)->cached(offset, size);
    }
    static void hint(FX_DOWNLOADHINTS* base, size_t offset, size_t size) {
        auto* ranges = static_cast<Ranges*>(base);
        if (offset < ranges->length)
            ranges->cached(offset, std::min(size, ranges->length - offset));
    }
    static int read(void* data, unsigned long offset, unsigned char* dst, unsigned long size) {
        auto& ranges = *static_cast<Ranges*>(data);
        if (!ranges.cached(offset, size)) {
            if (!ranges.probing) ranges.missingRead = true;
            return 0;
        }
        size_t pos = offset;
        while (size) {
            const size_t within = pos % ranges.block;
            const size_t count = std::min<size_t>(size, ranges.block - within);
            std::memcpy(dst, ranges.blocks[pos / ranges.block].get() + within, count);
            pos += count;
            dst += count;
            size -= static_cast<unsigned long>(count);
        }
        return 1;
    }

    // Commit one requested block at a time. Failed reads leave it absent and retryable.
    bool supply(int64_t offset, const unsigned char* data, int64_t size) {
        if (!data || size <= 0 || next.offset != offset || next.size != size) return false;
        auto& slot = blocks[static_cast<size_t>(offset) / block];
        if (slot) return false;
        auto bytes = std::make_unique<unsigned char[]>(static_cast<size_t>(size));
        std::memcpy(bytes.get(), data, static_cast<size_t>(size));
        slot = std::move(bytes);
        next = {};
        while (firstMissing < blocks.size() && blocks[firstMissing]) ++firstMissing;
        return true;
    }
};
}  // namespace scoop_pdf::reader

using namespace scoop_pdf::reader;
bool scoop_pdf::reader::rangeFailure(const Document* doc) {
    return doc->ranges && doc->ranges->missingRead;
}

extern "C" {
Document* scoop_pdf_range_create(int64_t length, int32_t block) {
    if (length <= 0 || length > INT_MAX || block < 4096 || block > 1048576) return nullptr;
    try {
        auto doc = std::make_unique<Document>();
        doc->ranges = std::make_shared<Ranges>(static_cast<size_t>(length), block);
        doc->access = {static_cast<unsigned long>(length), Ranges::read, doc->ranges.get()};
        std::lock_guard<std::mutex> lock(scoop_pdf::gate);
        scoop_pdf::initialize();
        doc->availability = FPDFAvail_Create(doc->ranges.get(), &doc->access);
        if (!doc->availability) return nullptr;
        return doc.release();
    } catch (...) { return nullptr; }
}

// -1 probes the document, -2 materializes document-wide objects, -3 checks
// form data. Non-negative values request the resources for exactly one page.
Need scoop_pdf_range_next(Document* doc, int32_t query) {
    auto& r = *doc->ranges;
    if (r.next.size) return r.next;
    if (r.missingRead) return {-1, 0};
    if (query == -2) {
        r.cached(0, r.length);
        return r.next;
    }
    try {
        std::lock_guard<std::mutex> lock(scoop_pdf::gate);
        // The availability API itself can attempt absent reads. Only
        // missing data after it promised availability is an input error.
        struct Probe {
            Ranges& ranges;
            explicit Probe(Ranges& r) : ranges(r) { ranges.probing = true; }
            ~Probe() { ranges.probing = false; }
        } probe(r);
        int status = PDF_DATA_ERROR;
        if (query == -1) status = FPDFAvail_IsDocAvail(doc->availability, &r);
        else if (query == -3) status = FPDFAvail_IsFormAvail(doc->availability, &r);
        else if (query >= 0) status = FPDFAvail_IsPageAvail(doc->availability, query, &r);
        if (status == PDF_DATA_AVAIL || (query == -3 && status == PDF_FORM_NOTEXIST)) {
            r.next = {};
            return {};
        }
        if (status == PDF_DATA_NOTAVAIL && r.next.size) return r.next;
    } catch (...) {}
    return {-1, 0};
}

bool scoop_pdf_range_supply(Document* doc, int64_t offset, const unsigned char* data, int64_t size) {
    try { return doc->ranges->supply(offset, data, size); }
    catch (...) { return false; }
}

int32_t scoop_pdf_range_open(Document* doc, const char* password, int64_t length) {
    try {
        const std::string key(length ? password : "", static_cast<size_t>(length));
        std::lock_guard<std::mutex> lock(scoop_pdf::gate);
        doc->handle = FPDFAvail_GetDocument(doc->availability, key.empty() ? nullptr : key.c_str());
        if (doc->handle) return 0;
        const auto status = FPDF_GetLastError();
        return status ? static_cast<int32_t>(status) : 3;
    } catch (...) { return -2; }
}
}
