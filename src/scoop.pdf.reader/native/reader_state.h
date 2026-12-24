#pragma once

#include "backend.h"
#include <pdfium/fpdf_dataavail.h>
#include <cstdio>
#include <memory>

namespace scoop_pdf::reader {
// The public FPDF_DOCUMENT borrows its byte source until it is closed.
struct Ranges;
struct Document {
    std::shared_ptr<Ranges> ranges;
    FPDF_AVAIL availability = nullptr;
    std::unique_ptr<unsigned char[]> input;
    std::FILE* file = nullptr;
    FPDF_FILEACCESS access{};
    FPDF_DOCUMENT handle = nullptr;
    bool inputFailed = false;
    ~Document() {
        if (handle || availability) {
            std::lock_guard<std::mutex> lock(gate);
            if (handle) FPDF_CloseDocument(handle);
            if (availability) FPDFAvail_Destroy(availability);
        }
        if (file) std::fclose(file);
    }
};

bool rangeFailure(const Document* doc);

// Page lifetime is nested inside a call protected by gate, or inside Text
// whose drop operation acquires the same lock.
struct Page {
    FPDF_PAGE page;
    explicit Page(Document* doc, int index) : page(FPDF_LoadPage(doc->handle, index)) {}
    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;
    ~Page() { if (page) FPDF_ClosePage(page); }
};
}  // namespace scoop_pdf::reader
