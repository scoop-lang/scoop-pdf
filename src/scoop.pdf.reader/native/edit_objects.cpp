#include "edit.h"
#include <pdfium/fpdf_text.h>

namespace scoop_pdf::editing {
namespace {

using TextPage = Owned<FPDF_TEXTPAGE, FPDFText_ClosePage>;
using Font = Owned<FPDF_FONT, FPDFFont_Close>;
using Bitmap = Owned<FPDF_BITMAP, FPDFBitmap_Destroy>;

FS_MATRIX nativeMatrix(Matrix m) {
    return {static_cast<float>(m.a), static_cast<float>(m.b), static_cast<float>(m.c),
            static_cast<float>(m.d), static_cast<float>(m.e), static_cast<float>(m.f)};
}

Color paint(FPDF_PAGEOBJECT object, bool stroke) {
    unsigned r, g, b, a;
    auto read = stroke ? FPDFPageObj_GetStrokeColor : FPDFPageObj_GetFillColor;
    if (!read(object, &r, &g, &b, &a)) return {0, 0, 0, -1};
    return {static_cast<int>(r), static_cast<int>(g), static_cast<int>(b), static_cast<int>(a)};
}

bool setPaint(FPDF_PAGEOBJECT object, Color color, bool stroke) {
    auto apply = stroke ? FPDFPageObj_SetStrokeColor : FPDFPageObj_SetFillColor;
    return apply(object, color.red, color.green, color.blue, color.alpha);
}

Status textOf(Session& s, FPDF_PAGEOBJECT object, FPDF_TEXTPAGE text, Span& result) {
    const int chars = FPDFText_CountChars(text);
    if (chars < 0) return failed;
    if (chars > s.charLimit) return limit;
    return s.readText(result, [&](FPDF_WCHAR* buf, unsigned long bytes) {
        return FPDFTextObj_GetText(object, text, buf, bytes);
    });
}

Status readPath(Session& s, FPDF_PAGEOBJECT object, ObjectInfo& result) {
    auto& path = s.snapshot.path;
    result.path.offset = static_cast<int64_t>(path.size());
    const int segments = FPDFPath_CountSegments(object);
    if (segments < 0 || !FPDFPath_GetDrawMode(object, &result.fillMode, &result.stroked))
        return failed;
    if (segments > s.itemLimit - result.path.offset) return limit;
    // PDFium represents a single cubic with three consecutive Bezier points.
    // Read runs linearly, retaining the close bit only on the endpoint.
    for (int i = 0; i < segments; ) {
        auto point = FPDFPath_GetPathSegment(object, i);
        if (!point) return failed;
        PathStep step{};
        step.kind = FPDFPathSegment_GetType(point);
        if (step.kind == FPDF_SEGMENT_UNKNOWN) return unsupported;
        const int arity = step.kind == FPDF_SEGMENT_BEZIERTO ? 3 : 1;
        Point* points[] = {&step.p1, &step.p2, &step.p3};
        for (int j = 0; j < arity; ++j) {
            point = FPDFPath_GetPathSegment(object, i++);
            float x, y;
            if (!point || FPDFPathSegment_GetType(point) != step.kind ||
                !FPDFPathSegment_GetPoint(point, &x, &y)) return badDocument;
            *points[j] = {x, y};
        }
        path.push_back(step);
        if (FPDFPathSegment_GetClose(point)) path.push_back({{}, {}, {}, 3});
        if (static_cast<int64_t>(path.size()) > s.itemLimit) return limit;
    }
    result.path.count = static_cast<int64_t>(path.size()) - result.path.offset;
    return ok;
}

Status describe(Session& s, FPDF_PAGE page, FPDF_PAGEOBJECT object, TextPage& text,
                ObjectInfo& result) {
    result.kind = FPDFPageObj_GetType(object);
    FS_RECTF rect;
    if (FPDFPageObj_GetBounds(object, &rect.left, &rect.bottom, &rect.right, &rect.top)) {
        result.box = boxOf(rect);
        result.hasBox = 1;
    }
    FS_MATRIX matrix;
    if (FPDFPageObj_GetMatrix(object, &matrix)) {
        result.matrix = {matrix.a, matrix.b, matrix.c, matrix.d, matrix.e, matrix.f};
        result.hasMatrix = 1;
    }
    result.fill = paint(object, false);
    result.stroke = paint(object, true);
    float width;
    if (FPDFPageObj_GetStrokeWidth(object, &width)) result.strokeWidth = width;
    switch (result.kind) {
        case FPDF_PAGEOBJ_TEXT: {
            if (!text) text.reset(FPDFText_LoadPage(page));
            float size;
            if (!text || !FPDFTextObj_GetFontSize(object, &size)) return failed;
            result.fontSize = size;
            return textOf(s, object, text.get(), result.text);
        }
        case FPDF_PAGEOBJ_PATH: return readPath(s, object, result);
        case FPDF_PAGEOBJ_IMAGE: {
            unsigned w, h;
            if (FPDFImageObj_GetImagePixelSize(object, &w, &h) && w <= INT32_MAX && h <= INT32_MAX) {
                result.width = static_cast<int>(w);
                result.height = static_cast<int>(h);
            }
            break;
        }
    }
    return ok;
}

// Changes stay local to this loaded page until GenerateContent. In particular,
// an unsupported glyph must never result in a silently shortened saved string.
// Never rewrite streams containing objects the PDFium generator would drop.
struct PageWrite {
    explicit PageWrite(Session& source) : session(source) {}
    Session& session;
    Page page;
    int count = 0;
    FPDF_PAGEOBJECT original = nullptr;
    int index = -1;

    Status load(int pageIndex, int objectIndex, int expected = FPDF_PAGEOBJ_UNKNOWN) {
        page = session.page(pageIndex);
        if (!page) return failed;
        count = FPDFPage_CountObjects(page.get());
        if (count < 0) return failed;
        if (count > session.itemLimit) return limit;
        if (objectIndex == -1) {
            if (count == INT32_MAX || count == session.itemLimit) return limit;
            index = count;
            return ok;
        }
        if (objectIndex < 0 || objectIndex >= count) return invalid;
        index = objectIndex;
        original = FPDFPage_GetObject(page.get(), index);
        if (!original) return failed;
        if (expected && FPDFPageObj_GetType(original) != expected) return invalid;
        for (int i = 0; i < count; ++i) {
            const int kind = FPDFPageObj_GetType(FPDFPage_GetObject(page.get(), i));
            if (kind == FPDF_PAGEOBJ_UNKNOWN || kind == FPDF_PAGEOBJ_SHADING) return unsupported;
        }
        return ok;
    }

    Status remove() {
        if (!original || !FPDFPage_RemoveObject(page.get(), original)) return failed;
        FPDFPageObj_Destroy(original);
        original = nullptr;
        return ok;
    }

    Status install(Object object) {
        if (!object) return failed;
        // Insert before removing the old object so its content stream and
        // stacking position are preserved, including for a one-object stream.
        const bool inserted = original
            ? FPDFPage_InsertObjectAtIndex(page.get(), object.release(), static_cast<size_t>(index))
            : FPDFPage_InsertObject(page.get(), object.release());
        if (!inserted) return failed; // Both insertion APIs consume object on failure.
        return original ? remove() : ok;
    }

    int64_t commit() {
        session.changing();
        if (!FPDFPage_GenerateContent(page.get())) return failed;
        return index;
    }
};

Status verifyText(PageWrite& write, FPDF_WIDESTRING requested, int64_t length) {
    TextPage text(FPDFText_LoadPage(write.page.get()));
    if (!text) return failed;
    auto object = FPDFPage_GetObject(write.page.get(), write.index);
    Span result{};
    auto status = textOf(write.session, object, text.get(), result);
    if (status != ok) return status;
    if (length != result.count) return unsupported;
    return std::equal(requested, requested + length,
                      write.session.snapshot.strings.data() + result.offset) ? ok : unsupported;
}

Object makePath(const PathStep* steps, int64_t length) {
    if (length < 2 || steps[0].kind != FPDF_SEGMENT_MOVETO) return {};
    Object object(FPDFPageObj_CreateNewPath(steps[0].p1.x, steps[0].p1.y));
    if (!object) return {};
    for (int64_t i = 1; i < length; ++i) {
        const auto& step = steps[i];
        bool success;
        switch (step.kind) {
            case FPDF_SEGMENT_MOVETO:
                success = FPDFPath_MoveTo(object.get(), step.p1.x, step.p1.y);
                break;
            case FPDF_SEGMENT_LINETO:
                success = FPDFPath_LineTo(object.get(), step.p1.x, step.p1.y);
                break;
            case FPDF_SEGMENT_BEZIERTO:
                success = FPDFPath_BezierTo(object.get(), step.p1.x, step.p1.y,
                    step.p2.x, step.p2.y, step.p3.x, step.p3.y);
                break;
            case 3: success = FPDFPath_Close(object.get()); break;
            default: return {};
        }
        if (!success) return {};
    }
    return object;
}
} // namespace
} // namespace scoop_pdf::editing

using namespace scoop_pdf::editing;

extern "C" {
int64_t scoop_pdf_edit_objects(Session* s, int pageIndex) {
    return access(s, [&]() -> int64_t {
        auto page = s->page(pageIndex);
        if (!page) return failed;
        const int n = FPDFPage_CountObjects(page.get());
        if (n < 0) return failed;
        if (n > s->itemLimit) return limit;
        TextPage text;
        for (int i = 0; i < n; ++i) {
            auto object = FPDFPage_GetObject(page.get(), i);
            if (!object) return failed;
            ObjectInfo info{};
            auto status = describe(*s, page.get(), object, text, info);
            if (status != ok) return status;
            s->snapshot.objects.push_back(info);
        }
        return n;
    });
}

ObjectInfo scoop_pdf_edit_object(Session* s, int64_t i) { return s->snapshot.objects[i]; }
PathStep scoop_pdf_edit_path_step(Session* s, int64_t i) { return s->snapshot.path[i]; }

int64_t scoop_pdf_edit_image_data(Session* s, int pageIndex, int index, bool decoded, int64_t max) {
    return access(s, [&]() -> int64_t {
        auto page = s->page(pageIndex);
        if (!page) return failed;
        auto image = FPDFPage_GetObject(page.get(), index);
        if (!image || FPDFPageObj_GetType(image) != FPDF_PAGEOBJ_IMAGE) return invalid;
        if (decoded) {
            unsigned w, h;
            if (!FPDFImageObj_GetImagePixelSize(image, &w, &h) || !w || !h) return failed;
            if (uint64_t(w) * h > uint64_t(max)) return limit;
        }
        auto read = decoded ? FPDFImageObj_GetImageDataDecoded : FPDFImageObj_GetImageDataRaw;
        const auto n = read(image, nullptr, 0);
        if (!n) return failed;
        if (uint64_t(n) > uint64_t(max) || uint64_t(n) > uint64_t(s->outputLimit)) return limit;
        auto& data = s->snapshot.output;
        data.resize(n);
        if (read(image, data.data(), n) != n) return failed;
        return static_cast<int64_t>(n);
    });
}

int64_t scoop_pdf_edit_remove_object(Session* s, int page, int index) {
    return access(s, [&]() -> int64_t {
        PageWrite write(*s);
        auto status = write.load(page, index);
        if (status != ok) return status;
        if (write.remove() != ok) return failed;
        return write.commit();
    });
}

int64_t scoop_pdf_edit_transform(Session* s, int page, int index, Matrix m, bool absolute) {
    return access(s, [&]() -> int64_t {
        PageWrite write(*s);
        auto status = write.load(page, index);
        if (status != ok) return status;
        auto apply = absolute ? FPDFPageObj_SetMatrix : FPDFPageObj_TransformF;
        auto matrix = nativeMatrix(m);
        if (!apply(write.original, &matrix)) return unsupported;
        return write.commit();
    });
}

int64_t scoop_pdf_edit_paint(Session* s, int page, int index, Color color, bool stroke) {
    return access(s, [&]() -> int64_t {
        PageWrite write(*s);
        auto status = write.load(page, index);
        if (status != ok) return status;
        const int kind = FPDFPageObj_GetType(write.original);
        if (kind != FPDF_PAGEOBJ_TEXT && kind != FPDF_PAGEOBJ_PATH) return unsupported;
        if (!setPaint(write.original, color, stroke)) return failed;
        return write.commit();
    });
}

int64_t scoop_pdf_edit_text(Session* s, int page, int index, FPDF_WIDESTRING value,
                            int64_t n, double x, double y, double size, Color color,
                            const uint8_t* bytes, int64_t length) {
    return access(s, [&]() -> int64_t {
        PageWrite write(*s);
        auto status = write.load(page, index, FPDF_PAGEOBJ_TEXT);
        if (status != ok) return status;
        if (write.original && !length) {
            // Reuse the exact font, render mode, colors and geometry.
            if (!FPDFText_SetText(write.original, value)) return unsupported;
        } else {
            if (length < 0 || length > INT32_MAX) return limit;
            FS_MATRIX matrix{1, 0, 0, 1, static_cast<float>(x), static_cast<float>(y)};
            if (write.original) {
                float existingSize;
                if (!FPDFPageObj_GetMatrix(write.original, &matrix) ||
                    !FPDFTextObj_GetFontSize(write.original, &existingSize)) return failed;
                size = existingSize;
                color = paint(write.original, false);
                if (color.alpha < 0) return unsupported;
            }
            Font font(length
                ? FPDFText_LoadFont(s->doc.get(), bytes, static_cast<uint32_t>(length),
                                    FPDF_FONT_TRUETYPE, true)
                : FPDFText_LoadStandardFont(s->doc.get(), "Helvetica"));
            if (!font) return unsupported;
            Object object(FPDFPageObj_CreateTextObj(s->doc.get(), font.get(), size));
            if (!object || !FPDFText_SetText(object.get(), value)) return unsupported;
            if (!setPaint(object.get(), color, false) ||
                !FPDFPageObj_SetMatrix(object.get(), &matrix)) return failed;
            if (write.original) {
                auto mode = FPDFTextObj_GetTextRenderMode(write.original);
                auto stroke = paint(write.original, true);
                float width;
                if (!FPDFTextObj_SetTextRenderMode(object.get(), mode)) return unsupported;
                if (stroke.alpha >= 0 && !setPaint(object.get(), stroke, true)) return failed;
                if (FPDFPageObj_GetStrokeWidth(write.original, &width) &&
                    !FPDFPageObj_SetStrokeWidth(object.get(), width)) return failed;
            }
            status = write.install(std::move(object));
            if (status != ok) return status;
        }
        status = verifyText(write, value, n);
        return status == ok ? write.commit() : status;
    });
}

int64_t scoop_pdf_edit_image(Session* s, int page, int index, Box box, int w, int h, int stride,
                             const uint8_t* data, int64_t size) {
    return access(s, [&]() -> int64_t {
        PageWrite write(*s);
        auto status = write.load(page, index, FPDF_PAGEOBJ_IMAGE);
        if (status != ok) return status;
        if (w <= 0 || h <= 0 || w > INT32_MAX / 4 || stride < 4 * w ||
            size != static_cast<int64_t>(h) * stride) return invalid;
        FS_MATRIX matrix{static_cast<float>(box.right - box.left), 0, 0,
                         static_cast<float>(box.top - box.bottom),
                         static_cast<float>(box.left), static_cast<float>(box.bottom)};
        if (write.original && !FPDFPageObj_GetMatrix(write.original, &matrix)) return failed;
        // Create a fresh image object even for replacement. Other pages may
        // reference the old image, and the caller's BGRA buffer is borrowed.
        Object image(FPDFPageObj_NewImageObj(s->doc.get()));
        Bitmap bitmap(FPDFBitmap_Create(w, h, 1));
        if (!image || !bitmap) return failed;
        const int targetStride = FPDFBitmap_GetStride(bitmap.get());
        auto* target = static_cast<uint8_t*>(FPDFBitmap_GetBuffer(bitmap.get()));
        if (!target || targetStride < w * 4) return failed;
        for (int64_t y = 0; y < h; ++y)
            std::memcpy(target + y * targetStride, data + y * stride, w * 4);
        if (!FPDFImageObj_SetBitmap(nullptr, 0, image.get(), bitmap.get()) ||
            !FPDFPageObj_SetMatrix(image.get(), &matrix)) return failed;
        status = write.install(std::move(image));
        return status == ok ? write.commit() : status;
    });
}

int64_t scoop_pdf_edit_path(Session* s, int page, int index, const PathStep* steps,
                           int64_t length, Color fill, Color stroke, double width, int fillMode) {
    return access(s, [&]() -> int64_t {
        PageWrite write(*s);
        auto status = write.load(page, index, FPDF_PAGEOBJ_PATH);
        if (status != ok) return status;
        if (length > s->itemLimit) return limit;
        auto path = makePath(steps, length);
        if (!path) return invalid;
        if (write.original) {
            FS_MATRIX matrix;
            if (!FPDFPageObj_GetMatrix(write.original, &matrix) ||
                !FPDFPageObj_SetMatrix(path.get(), &matrix)) return failed;
        }
        if (fill.alpha >= 0 && !setPaint(path.get(), fill, false)) return failed;
        if (stroke.alpha >= 0 && (!setPaint(path.get(), stroke, true) ||
            !FPDFPageObj_SetStrokeWidth(path.get(), width))) return failed;
        if (!FPDFPath_SetDrawMode(path.get(), fillMode, stroke.alpha >= 0)) return failed;
        status = write.install(std::move(path));
        return status == ok ? write.commit() : status;
    });
}
} // extern "C"
