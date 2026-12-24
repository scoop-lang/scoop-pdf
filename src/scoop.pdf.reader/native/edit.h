#pragma once

#include "backend.h"
#include <pdfium/fpdf_annot.h>
#include <pdfium/fpdf_edit.h>
#include <pdfium/fpdf_formfill.h>
#include <pdfium/fpdfview.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <vector>

namespace scoop_pdf::editing {

// Non-negative results are counts, offsets or indices. A write marks the
// session unsafe before the first PDFium call that can partially mutate it.
enum Status : int64_t {
    ok = 0, failed = -1, invalid = -2, denied = -3, limit = -4, unsupported = -5,
    badDocument = -6, badPassword = -7, outputError = -8, poisoned = -9
};

template<class T, void (*Release)(T)>
struct Releaser {
    void operator()(T value) const { Release(value); }
};
template<class T, void (*Release)(T)>
using Owned = std::unique_ptr<std::remove_pointer_t<T>, Releaser<T, Release>>;
using Document = Owned<FPDF_DOCUMENT, FPDF_CloseDocument>;
using Page = Owned<FPDF_PAGE, FPDF_ClosePage>;
using Annotation = Owned<FPDF_ANNOTATION, FPDFPage_CloseAnnot>;
using Object = Owned<FPDF_PAGEOBJECT, FPDFPageObj_Destroy>;

struct Box {
    double left, bottom, right, top;
};
struct Color {
    int32_t red, green, blue, alpha;
};
struct Point {
    double x, y;
};
struct Span {
    int64_t offset, count;
};
struct Matrix {
    double a, b, c, d, e, f;
};
struct PathStep {
    Point p1, p2, p3;
    int32_t kind;
};
struct ObjectInfo {
    Box box;
    Matrix matrix;
    Span text, path;
    Color fill, stroke;
    double fontSize, strokeWidth;
    int32_t kind, hasBox, hasMatrix, width, height, fillMode, stroked;
};
struct AnnotationInfo {
    Box box;
    Color color;
    Span text, author, quads, strokes;
    double width;
    int32_t kind, flags;
};
struct Field {
    Box box;
    Span name, value, options, exportValue;
    int32_t index, kind, flags, checked;
};
struct Choice {
    Span label;
    int32_t selected;
};

struct Snapshot {
    std::vector<FPDF_WCHAR> strings;
    std::vector<ObjectInfo> objects;
    std::vector<PathStep> path;
    std::vector<AnnotationInfo> annotations;
    std::vector<Field> fields;
    std::vector<Choice> choices;
    std::vector<Point> points;
    std::vector<Span> strokes;
    std::vector<uint8_t> output;
};

struct Session {
    // The memory used by FPDF_LoadMemDocument64 must outlive the handle.
    std::vector<uint8_t> input;
    Document doc;
    int64_t itemLimit = 0;
    int64_t charLimit = 0;
    int64_t byteLimit = 0;
    int64_t outputLimit = 0;
    bool compromised = false;
    Snapshot snapshot;

    void changing() { compromised = true; }
    int pages() const { return FPDF_GetPageCount(doc.get()); }
    Page page(int index) const { return Page(FPDF_LoadPage(doc.get(), index)); }

    // All string lengths in the PDFium calls used here are bytes, including
    // a trailing UTF-16 NUL. Span lengths exclude that terminator.
    template<class Read>
    Status readText(Span& result, Read read, bool optional = false) {
        const unsigned long bytes = read(nullptr, 0);
        if (bytes == 0) return optional ? ok : failed;
        if (bytes % 2 != 0) return failed;
        auto& strings = snapshot.strings;
        if (uint64_t(bytes) > uint64_t(byteLimit) - uint64_t(strings.size()) * 2)
            return limit;
        const auto start = strings.size();
        strings.resize(start + bytes / 2);
        if (read(strings.data() + start, bytes) != bytes || strings.back() != 0)
            return failed;
        result = {static_cast<int64_t>(start), static_cast<int64_t>(bytes / 2 - 1)};
        return ok;
    }
};

// No managed code runs under the PDFium gate. A snapshot is valid until
// the next access on this owner-thread-only session.
template<class Action>
int64_t access(Session* session, Action action) noexcept {
    try {
        std::lock_guard<std::mutex> lock(scoop_pdf::gate);
        if (session->compromised) return poisoned;
        session->snapshot = {};
        const int64_t result = action();
        if (result >= 0) session->compromised = false;
        return result;
    } catch (...) {
        return failed;
    }
}

inline Box boxOf(const FS_RECTF& r) {
    return {r.left, r.bottom, r.right, r.top};
}
inline FS_RECTF rectOf(Box box) {
    return {static_cast<float>(box.left), static_cast<float>(box.top),
            static_cast<float>(box.right), static_cast<float>(box.bottom)};
}

int64_t serialize(Session& session, FPDF_DOCUMENT doc, bool incremental);
} // namespace scoop_pdf::editing
