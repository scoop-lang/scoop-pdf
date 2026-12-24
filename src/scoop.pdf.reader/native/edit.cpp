#include "edit.h"
#include <pdfium/fpdf_save.h>
#include <pdfium/fpdf_signature.h>
#include <pdfium/scoop_pdfium.h>

namespace scoop_pdf::editing {
namespace {
thread_local Status openError;

struct Output : FPDF_FILEWRITE {
    explicit Output(Session& s) : FPDF_FILEWRITE{1, append}, session(s) {}
    Session& session;
    Status status = ok;

    static int append(FPDF_FILEWRITE* base, const void* data, unsigned long bytes) noexcept {
        auto* sink = static_cast<Output*>(base);
        if (sink->status != ok) return 0;
        auto& buffer = sink->session.snapshot.output;
        const auto remaining = sink->session.outputLimit - static_cast<int64_t>(buffer.size());
        if (static_cast<int64_t>(bytes) > remaining) {
            sink->status = limit;
            return 0;
        }
        try {
            const auto* first = static_cast<const uint8_t*>(data);
            if (bytes) buffer.insert(buffer.end(), first, first + bytes);
        } catch (...) {
            sink->status = outputError;
            return 0;
        }
        return 1;
    }
};
} // namespace

int64_t serialize(Session& session, FPDF_DOCUMENT doc, bool incremental) {
    if (FPDF_GetPageCount(doc) < 1) return invalid;
    if (incremental && session.input.empty()) return unsupported;
    Output sink(session);
    const auto flags = incremental ? FPDF_INCREMENTAL : FPDF_NO_INCREMENTAL;
    const bool written = FPDF_SaveAsCopy(doc, &sink, flags);
    const auto& output = session.snapshot.output;
    if (sink.status != ok) return sink.status;
    if (!written || output.empty()) return outputError;
    // PDFium may fall back to a full save when the input has no usable xref.
    if (incremental && (output.size() <= session.input.size() ||
        !std::equal(session.input.begin(), session.input.end(), output.begin())))
        return unsupported;
    return static_cast<int64_t>(output.size());
}
} // namespace scoop_pdf::editing

using namespace scoop_pdf::editing;
extern "C" {
Session* scoop_pdf_edit_open(const uint8_t* data, int64_t size, const char* password,
                             int64_t passwordLength, int64_t items, int64_t chars,
                             int64_t bytes, int64_t outputLimit) noexcept {
    openError = failed;
    try {
        std::lock_guard<std::mutex> lock(scoop_pdf::gate);
        scoop_pdf::initialize();
        auto session = std::make_unique<Session>();
        session->itemLimit = std::min<int64_t>(items, INT32_MAX);
        session->charLimit = chars;
        session->byteLimit = bytes;
        session->outputLimit = outputLimit;
        if (size == 0) {
            session->doc.reset(FPDF_CreateNewDocument());
        } else {
            session->input.assign(data, data + size);
            const std::string pass(passwordLength ? password : "", static_cast<size_t>(passwordLength));
            session->doc.reset(FPDF_LoadMemDocument64(session->input.data(), session->input.size(),
                                                     pass.empty() ? nullptr : pass.c_str()));
            if (!session->doc)
                openError = FPDF_GetLastError() == FPDF_ERR_PASSWORD ? badPassword : badDocument;
        }
        return session->doc ? session.release() : nullptr;
    } catch (...) {
        return nullptr;
    }
}
int64_t scoop_pdf_edit_error() { return openError; }
void scoop_pdf_edit_close(Session* s) {
    std::lock_guard<std::mutex> lock(scoop_pdf::gate);
    delete s;
}
int64_t scoop_pdf_edit_count(Session* s) {
    return access(s, [&]() -> int64_t {
        const int pages = s->pages();
        if (pages < 0) return badDocument;
        return pages;
    });
}
int64_t scoop_pdf_edit_permissions(Session* s) {
    return access(s, [&]() -> int64_t {
        // PDFium reports zero when no parser exists, including newly created files.
        uint32_t permissions = s->input.empty() ? UINT32_MAX : FPDF_GetDocPermissions(s->doc.get());
        // Traverse inherited /FT entries as well as top-level signature fields.
        const auto restrictPermissions = [](FPDF_SIGNATURE signature, void* context) -> int {
            auto& mask = *static_cast<uint32_t*>(context);
            switch (FPDFSignatureObj_GetDocMDPPermission(signature)) {
                case 0: break;
                case 1: mask &= ~(8u | 32u | 256u | 1024u); break;
                case 2: mask &= ~(8u | 32u | 1024u); break;
                case 3: mask &= ~(8u | 1024u); break;
                default: return 0;
            }
            return 1;
        };
        if (!scoop_pdfium_visit_signatures(s->doc.get(), restrictPermissions, &permissions))
            return badDocument;
        return static_cast<int64_t>(permissions);
    });
}
int64_t scoop_pdf_edit_save(Session* s, bool incremental) {
    return access(s, [&] { return serialize(*s, s->doc.get(), incremental); });
}
bool scoop_pdf_edit_copy(Session* s, void* target, int64_t bytes) {
    auto& data = s->snapshot.output;
    if (bytes <= 0 || static_cast<uint64_t>(bytes) != data.size()) return false;
    std::memcpy(target, data.data(), data.size());
    std::vector<uint8_t>().swap(data);
    return true;
}
bool scoop_pdf_edit_string(Session* s, int64_t start, int64_t count, void* target, int64_t bytes) {
    const auto& data = s->snapshot.strings;
    if (start < 0 || count < 0 || start > static_cast<int64_t>(data.size()) ||
        count > static_cast<int64_t>(data.size()) - start || count * 2 != bytes) return false;
    if (bytes) std::memcpy(target, data.data() + start, static_cast<size_t>(bytes));
    return true;
}
}
