#include "edit.h"
#include <pdfium/scoop_pdfium.h>

namespace scoop_pdf::editing {
namespace {
// The caller validates the insertion point and host policy. Check the
// backend's current page count and narrow indices before touching any page.
Status indices(Session& source, const int64_t* values, int64_t length,
               bool unique, std::vector<int>& pages) {
    const int count = source.pages();
    if (count < 1 || length < 1 || length > INT32_MAX) return invalid;
    std::vector<bool> seen(unique ? count : 0);
    pages.reserve(static_cast<size_t>(length));
    for (int64_t i = 0; i < length; ++i) {
        const int64_t value = values[i];
        if (value < 0 || value >= count) return invalid;
        if (unique) {
            if (seen[value]) return invalid;
            seen[value] = true;
        }
        pages.push_back(static_cast<int>(value));
    }
    return ok;
}
} // namespace
} // namespace scoop_pdf::editing

using namespace scoop_pdf::editing;

extern "C" {
int64_t scoop_pdf_edit_blank(Session* s, int index, double width, double height) {
    return access(s, [&]() -> Status {
        const int before = s->pages();
        if (index < 0 || index > before || before == INT32_MAX) return invalid;
        s->changing();
        if (!scoop_pdfium_prepare_page_change(s->doc.get(), -1)) return unsupported;
        Page page(FPDFPage_New(s->doc.get(), index, width, height));
        return page && s->pages() == before + 1 ? ok : failed;
    });
}

int64_t scoop_pdf_edit_remove_page(Session* s, int index) {
    return access(s, [&]() -> Status {
        const int before = s->pages();
        if (index < 0 || index >= before) return invalid;
        s->changing();
        if (!scoop_pdfium_prepare_page_change(s->doc.get(), index)) return unsupported;
        FPDFPage_Delete(s->doc.get(), index);
        return s->pages() == before - 1 ? ok : failed;
    });
}

int64_t scoop_pdf_edit_rotate(Session* s, int index, int turn) {
    return access(s, [&]() -> Status {
        auto page = s->page(index);
        if (!page) return failed;
        const int previous = FPDFPage_GetRotation(page.get());
        if (previous < 0) return failed;
        const int rotation = (previous + turn) % 4;
        if (rotation == previous) return ok;
        s->changing();
        FPDFPage_SetRotation(page.get(), rotation);
        return FPDFPage_GetRotation(page.get()) == rotation ? ok : failed;
    });
}

int64_t scoop_pdf_edit_move(Session* s, const int64_t* values, int64_t size, int at) {
    return access(s, [&]() -> Status {
        std::vector<int> pages;
        const Status status = indices(*s, values, size, true, pages);
        if (status != ok) return status;
        const int count = s->pages();
        if (at < 0 || at > count - size) return invalid;
        s->changing();
        if (!scoop_pdfium_prepare_page_change(s->doc.get(), -1)) return unsupported;
        return FPDF_MovePages(s->doc.get(), pages.data(), static_cast<size_t>(size), at)
            && s->pages() == count ? ok : failed;
    });
}

int64_t scoop_pdf_edit_import(Session* s, Session* from, const int64_t* values,
                              int64_t size, int at) {
    return access(s, [&]() -> Status {
        if (s == from) return invalid;
        if (from->compromised) return poisoned;
        const int count = s->pages();
        if (at < 0 || at > count || size > INT32_MAX - count) return invalid;
        std::vector<int> pages;
        const Status status = indices(*from, values, size, false, pages);
        if (status != ok) return status;
        s->changing();
        return scoop_pdfium_import_pages(s->doc.get(), from->doc.get(), pages.data(),
                                       static_cast<size_t>(size), at)
            && s->pages() == count + size ? ok : failed;
    });
}

int64_t scoop_pdf_edit_extract(Session* s, const int64_t* values, int64_t size) {
    return access(s, [&]() -> int64_t {
        std::vector<int> pages;
        const Status status = indices(*s, values, size, false, pages);
        if (status != ok) return status;
        Document result(FPDF_CreateNewDocument());
        if (!result || !scoop_pdfium_import_pages(result.get(), s->doc.get(), pages.data(),
                                                static_cast<size_t>(size), 0) ||
            FPDF_GetPageCount(result.get()) != size) return failed;
        return serialize(*s, result.get(), false);
    });
}
}
