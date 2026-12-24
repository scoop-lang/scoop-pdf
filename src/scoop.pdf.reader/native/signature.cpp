#include "reader_state.h"
#include <pdfium/fpdf_save.h>
#include <pdfium/fpdf_signature.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <type_traits>

#include <pdfium/scoop_pdfium.h>

namespace {
using Bytes = std::vector<unsigned char>;
constexpr size_t kMaxOutput = 268435456;
constexpr size_t kMaxContents = 1048576;
constexpr size_t kSignatureBudget = 16777216;
struct Interval { int64_t begin, end, revision; };
struct Signature {
    Interval gap{};
    Bytes cms, reason;
};
struct Result : FPDF_FILEWRITE {
    Result() : FPDF_FILEWRITE{1, append} {}
    std::string output;
    std::vector<Signature> signatures;
    size_t remaining = kSignatureBudget;
    bool failed = false;

    static int append(FPDF_FILEWRITE* stream, const void* data, unsigned long size) noexcept {
        auto& result = *static_cast<Result*>(stream);
        if (result.failed || size > kMaxOutput - result.output.size()) {
            result.failed = true;
            return 0;
        }
        try {
            result.output.append(static_cast<const char*>(data), size);
            return 1;
        } catch (...) {
            result.failed = true;
            return 0;
        }
    }
};

// The pinned serializer sorts dictionary keys and writes decimal integers
// with a leading space. Require this exact prefix in the *new* object. Never
// patch the original revision or search the input for an arbitrary placeholder.
bool fixRange(Result& result, uint32_t number, size_t original, size_t capacity) {
    auto& file = result.output;
    const std::string header = std::to_string(number) + " 0 obj\r\n<</ByteRange[ 0 ";
    const std::string marker = "1000000001 1000000002 1000000003";
    const std::string prefix = header + marker + "]/Contents";
    const size_t at = file.find(prefix, original);
    if (at == std::string::npos || file.find(prefix, at + 1) != std::string::npos ||
        (at > original && file[at - 1] != '\n')) return false;
    const size_t begin = at + prefix.size();
    const size_t end = begin + 2 * capacity + 2;
    if (end >= file.size() || file[begin] != '<' || file[end - 1] != '>' ||
        file[end] != '/' || file.find_first_not_of('0', begin + 1) != end - 1) return false;
    char digits[40];
    int length = std::snprintf(digits, sizeof digits, "%10u %10u %10u",
                               static_cast<unsigned>(begin), static_cast<unsigned>(end),
                               static_cast<unsigned>(file.size() - end));
    if (length != static_cast<int>(marker.size())) return false;
    file.replace(at + header.size(), marker.size(), digits, marker.size());
    result.signatures.emplace_back();
    result.signatures.back().gap = {static_cast<int64_t>(begin), static_cast<int64_t>(end),
                                    static_cast<int64_t>(file.size())};
    return true;
}

int nibble(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
bool space(unsigned char c) {
    return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 || c == 32;
}

// Require the gap to contain only this exact /Contents string. A valid
// detached CMS for an arbitrary subset is not a signature of the document.
bool matches(const unsigned char* input, size_t size, const Signature& sig) {
    const auto gap = sig.gap;
    if (gap.begin < 9 || gap.end <= gap.begin + 2 || gap.revision <= gap.end ||
        static_cast<uint64_t>(gap.revision) > size || input[gap.begin] != '<' ||
        input[gap.end - 1] != '>') return false;
    auto keyEnd = gap.begin;
    while (keyEnd > 0 && space(input[keyEnd - 1])) --keyEnd;
    if (keyEnd < 9 || std::memcmp(input + keyEnd - 9, "/Contents", 9)) return false;
    auto eof = gap.revision;
    while (eof > gap.end && space(input[eof - 1])) --eof;
    if (eof - gap.end < 5 || std::memcmp(input + eof - 5, "%%EOF", 5)) return false;
    size_t digit = 0;
    for (auto i = gap.begin + 1; i < gap.end - 1; ++i) {
        if (space(input[i])) continue;
        const int n = nibble(input[i]);
        if (n < 0 || digit / 2 >= sig.cms.size()) return false;
        const unsigned char byte = sig.cms[digit / 2];
        if (n != ((digit & 1) ? byte & 15 : byte >> 4)) return false;
        ++digit;
    }
    return digit == 2 * sig.cms.size();
}

struct Scan {
    Result& result;
    const unsigned char* input;
    size_t size;

    static int accept(FPDF_SIGNATURE handle, void* context) noexcept {
        try { return static_cast<Scan*>(context)->read(handle); }
        catch (...) { return 0; }
    }
    int read(FPDF_SIGNATURE handle) {
        if (result.signatures.size() >= 256) return 0;
        result.signatures.emplace_back();
        auto& sig = result.signatures.back();
        const auto n = FPDFSignatureObj_GetReason(handle, nullptr, 0);
        if (n > result.remaining || n % 2) return 0;
        result.remaining -= n;
        sig.reason.resize(n);
        if (n && FPDFSignatureObj_GetReason(handle, sig.reason.data(), n) != n) return 0;
        char filter[64]{};
        auto len = FPDFSignatureObj_GetSubFilter(handle, filter, sizeof filter);
        if (!len || len > sizeof filter ||
            !((len == sizeof "adbe.pkcs7.detached" && !std::memcmp(filter, "adbe.pkcs7.detached", len)) ||
              (len == sizeof "ETSI.CAdES.detached" && !std::memcmp(filter, "ETSI.CAdES.detached", len))))
            return 1;
        int parts[4]{};
        if (FPDFSignatureObj_GetByteRange(handle, parts, 4) != 4 || parts[0] ||
            parts[1] <= 0 || parts[2] <= parts[1] || parts[3] <= 0) return 1;
        sig.gap = {parts[1], parts[2], static_cast<int64_t>(parts[2]) + parts[3]};
        const auto count = FPDFSignatureObj_GetContents(handle, nullptr, 0);
        if (!count || count > kMaxContents || count > result.remaining) return 0;
        result.remaining -= count;
        sig.cms.resize(count);
        if (FPDFSignatureObj_GetContents(handle, sig.cms.data(), count) != count ||
            !matches(input, size, sig)) {
            sig.gap = {};
            sig.cms.clear();
        }
        return 1;
    }
};
}  // namespace

extern "C" {
// Query the already unlocked document. Presence is independent of whether
// this build can verify the signature's subfilter or parse its CMS payload.
int32_t scoop_pdf_has_signatures(scoop_pdf::reader::Document* doc) {
    try {
        std::lock_guard<std::mutex> lock(scoop_pdf::gate);
        bool found = false;
        auto stop = [](FPDF_SIGNATURE, void* context) -> int {
            *static_cast<bool*>(context) = true;
            return 0;
        };
        const bool complete = scoop_pdfium_visit_signatures(doc->handle, stop, &found);
        return found ? 1 : (complete ? 0 : -1);
    } catch (...) { return -1; }
}

Result* scoop_pdf_signatures(const unsigned char* data, int64_t length, const char* reason,
                             int64_t n, int32_t capacity) {
    if (!data || length <= 0 || length > static_cast<int64_t>(kMaxOutput)) return nullptr;
    try {
        auto result = std::make_unique<Result>();
        std::lock_guard<std::mutex> lock(scoop_pdf::gate);
        scoop_pdf::initialize();
        auto doc = FPDF_LoadMemDocument64(data, static_cast<size_t>(length), nullptr);
        if (!doc) return nullptr;
        std::unique_ptr<std::remove_pointer_t<FPDF_DOCUMENT>, decltype(&FPDF_CloseDocument)> close(doc, FPDF_CloseDocument);
        if (capacity) {
            const auto number = scoop_pdfium_add_signature(doc, n ? reason : "", n, capacity);
            if (!number || !FPDF_SaveAsCopy(doc, result.get(), FPDF_INCREMENTAL) ||
                result->failed || result->output.size() <= static_cast<size_t>(length) ||
                std::memcmp(result->output.data(), data, length) ||
                !fixRange(*result, number, length, capacity)) return nullptr;
        } else {
            Scan visit{*result, data, static_cast<size_t>(length)};
            if (!scoop_pdfium_visit_signatures(doc, Scan::accept, &visit)) return nullptr;
        }
        return result.release();
    } catch (...) { return nullptr; }
}
void scoop_pdf_signature_drop(Result* result) { delete result; }
int64_t scoop_pdf_signature_count(Result* result) { return result->signatures.size(); }
Interval scoop_pdf_signature_gap(Result* result, int64_t i) { return result->signatures[i].gap; }
int64_t scoop_pdf_signature_bytes(Result* result, int64_t i, int32_t field, void* out, int64_t n) {
    const auto& sig = result->signatures[i];
    const auto& bytes = field == 1 ? sig.cms : sig.reason;
    const size_t size = field == 0 ? result->output.size() : bytes.size();
    const void* data = field == 0 ? static_cast<const void*>(result->output.data()) : bytes.data();
    if (n > 0 && size == static_cast<uint64_t>(n)) std::memcpy(out, data, size);
    return static_cast<int64_t>(size);
}
}
