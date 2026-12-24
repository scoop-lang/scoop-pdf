#include "edit.h"
#include <iomanip>
#include <locale>
#include <sstream>

namespace scoop_pdf::editing {
namespace {

constexpr int lockedContents = 1 << 9;
constexpr int immutable = FPDF_ANNOT_FLAG_READONLY | FPDF_ANNOT_FLAG_LOCKED;

bool markup(int kind) {
    return kind == FPDF_ANNOT_HIGHLIGHT || kind == FPDF_ANNOT_UNDERLINE ||
           kind == FPDF_ANNOT_STRIKEOUT || kind == FPDF_ANNOT_SQUIGGLY;
}

bool supported(int kind) {
    return markup(kind) || kind == FPDF_ANNOT_INK || kind == FPDF_ANNOT_TEXT ||
           kind == FPDF_ANNOT_SQUARE || kind == FPDF_ANNOT_CIRCLE || kind == FPDF_ANNOT_FREETEXT;
}

Color readColor(FPDF_ANNOTATION annot, int kind) {
    unsigned r, g, b, a;
    bool found = FPDFAnnot_GetColor(annot, FPDFANNOT_COLORTYPE_Color, &r, &g, &b, &a);
    // PDFium deliberately refuses GetColor once an appearance exists.
    // Recover the actual paint from the path for a rendered annotation.
    if (!found && supported(kind) && FPDFAnnot_GetObjectCount(annot) > 0) {
        auto obj = FPDFAnnot_GetObject(annot, 0);
        if (obj && FPDFPageObj_GetType(obj) == FPDF_PAGEOBJ_PATH) {
            int mode = 0, stroke = 0;
            if (FPDFPath_GetDrawMode(obj, &mode, &stroke)) {
                auto read = stroke ? FPDFPageObj_GetStrokeColor : FPDFPageObj_GetFillColor;
                found = read(obj, &r, &g, &b, &a);
            }
        }
    }
    if (!found || r > 255 || g > 255 || b > 255 || a > 255) return {0, 0, 0, -1};
    return {static_cast<int>(r), static_cast<int>(g), static_cast<int>(b), static_cast<int>(a)};
}

Status loadGeometry(Session& s, FPDF_ANNOTATION annot, AnnotationInfo& info) {
    auto& points = s.snapshot.points;
    auto& strokes = s.snapshot.strokes;
    const auto start = static_cast<int64_t>(points.size());
    const auto count = FPDFAnnot_CountAttachmentPoints(annot);
    if (count > static_cast<size_t>((s.itemLimit - start) / 4)) return limit;
    info.quads = {start, static_cast<int64_t>(count)};
    for (size_t i = 0; i < count; ++i) {
        FS_QUADPOINTSF quad;
        if (!FPDFAnnot_GetAttachmentPoints(annot, i, &quad)) return failed;
        // PDFium uses Z-order. The public API walks around the perimeter.
        points.push_back({quad.x1, quad.y1});
        points.push_back({quad.x2, quad.y2});
        points.push_back({quad.x4, quad.y4});
        points.push_back({quad.x3, quad.y3});
    }
    if (info.kind != FPDF_ANNOT_INK) return ok;
    const auto paths = FPDFAnnot_GetInkListCount(annot);
    if (paths > static_cast<size_t>(s.itemLimit - static_cast<int64_t>(strokes.size()))) return limit;
    info.strokes = {static_cast<int64_t>(strokes.size()), static_cast<int64_t>(paths)};
    std::vector<FS_POINTF> path;
    for (unsigned long i = 0; i < paths; ++i) {
        const auto length = FPDFAnnot_GetInkListPath(annot, i, nullptr, 0);
        if (length > static_cast<size_t>(s.itemLimit - static_cast<int64_t>(points.size())))
            return limit;
        path.resize(length);
        if (length && FPDFAnnot_GetInkListPath(annot, i, path.data(), length) != length)
            return failed;
        strokes.push_back({static_cast<int64_t>(points.size()), static_cast<int64_t>(length)});
        for (auto p : path) points.push_back({p.x, p.y});
    }
    return ok;
}

Status describeAnnotation(Session& s, FPDF_ANNOTATION annot, AnnotationInfo& info) {
    FS_RECTF rect;
    if (!FPDFAnnot_GetRect(annot, &rect)) return badDocument;
    info.kind = FPDFAnnot_GetSubtype(annot);
    info.box = boxOf(rect);
    info.flags = FPDFAnnot_GetFlags(annot);
    info.color = readColor(annot, info.kind);
    float x, y, width;
    info.width = FPDFAnnot_GetBorder(annot, &x, &y, &width) ? width : 1;
    auto read = [&](const char* key, Span& span) {
        return s.readText(span, [&](FPDF_WCHAR* buf, unsigned long n) {
            return FPDFAnnot_GetStringValue(annot, key, buf, n);
        }, true);
    };
    auto status = read("Contents", info.text);
    if (status != ok) return status;
    if (info.kind != FPDF_ANNOT_WIDGET) {
        status = read("T", info.author);
        if (status != ok) return status;
    }
    return loadGeometry(s, annot, info);
}

FS_POINTF nativePoint(Point p) { return {static_cast<float>(p.x), static_cast<float>(p.y)}; }

FS_QUADPOINTSF quadOf(const Point* p) {
    auto a = nativePoint(p[0]), b = nativePoint(p[1]);
    auto c = nativePoint(p[2]), d = nativePoint(p[3]);
    return {a.x, a.y, b.x, b.y, d.x, d.y, c.x, c.y};
}

Status writeGeometry(Session& s, FPDF_ANNOTATION annot, const AnnotationInfo& info, bool replacing) {
    auto& points = s.snapshot.points;
    for (int64_t i = 0; i < info.quads.count; ++i) {
        auto quad = quadOf(points.data() + info.quads.offset + 4 * i);
        bool written = replacing ? FPDFAnnot_SetAttachmentPoints(annot, i, &quad)
                                 : FPDFAnnot_AppendAttachmentPoints(annot, &quad);
        if (!written) return failed;
    }
    if (info.strokes.count) {
        if (replacing && !FPDFAnnot_RemoveInkList(annot)) return failed;
        std::vector<FS_POINTF> path;
        for (int64_t i = 0; i < info.strokes.count; ++i) {
            auto span = s.snapshot.strokes[info.strokes.offset + i];
            path.clear();
            for (int64_t j = 0; j < span.count; ++j)
                path.push_back(nativePoint(points[span.offset + j]));
            if (FPDFAnnot_AddInkStroke(annot, path.data(), path.size()) != i) return failed;
        }
    }
    auto rect = rectOf(info.box);
    return FPDFAnnot_SetRect(annot, &rect) ? ok : failed;
}

Point interpolate(Point a, Point b, double t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

// Generate a portable normal appearance from the same editable /QuadPoints
// or /InkList. PDFium's default highlight renderer replaces rotated quads by
// axis-aligned rectangles. No user text is interpolated into PDF operators.
Status appearance(Session& s, FPDF_ANNOTATION annot, const AnnotationInfo& info) {
    if (!markup(info.kind) && info.kind != FPDF_ANNOT_INK) return ok;
    const Color color = info.color;
    if (color.alpha < 0) return unsupported;
    if (!std::isfinite(info.width) || info.width < 0) return badDocument;
    for (Point p : s.snapshot.points) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) return badDocument;
    }
    const bool fill = info.kind == FPDF_ANNOT_HIGHLIGHT;
    std::ostringstream path;
    path.imbue(std::locale::classic());
    path << std::fixed << std::setprecision(6) << "q ";
    // FPDFAnnot_SetAP supplies /GS when /CA is translucent.
    if (color.alpha < 255) path << "/GS gs ";
    path << color.red / 255.0 << ' ' << color.green / 255.0 << ' ' << color.blue / 255.0
         << (fill ? " rg " : " RG ");
    if (!fill) path << info.width << " w 1 J 1 j ";
    auto point = [&](Point p, char op) { path << p.x << ' ' << p.y << ' ' << op << ' '; };
    const auto& points = s.snapshot.points;
    if (markup(info.kind)) {
        for (int64_t i = 0; i < info.quads.count; ++i) {
            const Point* p = points.data() + info.quads.offset + i * 4;
            if (fill) {
                point(p[0], 'm');
                for (int j = 1; j < 4; ++j) point(p[j], 'l');
                path << "h f ";
            } else if (info.kind == FPDF_ANNOT_SQUIGGLY) {
                const double width = std::hypot(p[2].x - p[3].x, p[2].y - p[3].y);
                const double step = std::max(1.0, 1.5 * info.width);
                const int n = static_cast<int>(std::clamp(std::ceil(width / step), 2., 2048.));
                point(p[3], 'm');
                for (int j = 1; j <= n; ++j) {
                    const double t = double(j) / n;
                    auto bottom = interpolate(p[3], p[2], t);
                    auto top = interpolate(p[0], p[1], t);
                    point(interpolate(bottom, top, j % 2 ? 0.15 : 0.), 'l');
                }
                path << "S ";
            } else {
                const double t = info.kind == FPDF_ANNOT_STRIKEOUT ? 0.5 : 0.05;
                point(interpolate(p[3], p[0], t), 'm');
                point(interpolate(p[2], p[1], t), 'l');
                path << "S ";
            }
            if (path.tellp() > s.byteLimit) return limit;
        }
    } else {
        for (int64_t i = 0; i < info.strokes.count; ++i) {
            auto stroke = s.snapshot.strokes[info.strokes.offset + i];
            if (stroke.count < 1) return badDocument;
            point(points[stroke.offset], 'm');
            if (stroke.count == 1) point(points[stroke.offset], 'l');
            for (int64_t j = 1; j < stroke.count; ++j) {
                point(points[stroke.offset + j], 'l');
                if ((j & 255) == 0 && path.tellp() > s.byteLimit) return limit;
            }
            path << "S ";
            if (path.tellp() > s.byteLimit) return limit;
        }
    }
    path << "Q";
    const auto bytes = path.str();
    std::vector<FPDF_WCHAR> wide(bytes.begin(), bytes.end());
    wide.push_back(0);
    return FPDFAnnot_SetAP(annot, FPDF_ANNOT_APPEARANCEMODE_NORMAL, wide.data()) ? ok : failed;
}

Status applyStyle(Session& s, FPDF_ANNOTATION annot, const AnnotationInfo& info) {
    const auto& color = info.color;
    if (!FPDFAnnot_SetAP(annot, FPDF_ANNOT_APPEARANCEMODE_NORMAL, nullptr)) return failed;
    if (info.kind != FPDF_ANNOT_TEXT && info.kind != FPDF_ANNOT_FREETEXT &&
        !FPDFAnnot_SetBorder(annot, 0, 0, info.width)) return failed;
    if (color.alpha >= 0 && !FPDFAnnot_SetColor(annot, FPDFANNOT_COLORTYPE_Color,
            color.red, color.green, color.blue, color.alpha)) return failed;
    return appearance(s, annot, info);
}

template<class Action>
int64_t updateAnnotation(Session* s, int pageIndex, int index, bool content, Action action) {
    return access(s, [&]() -> Status {
        auto page = s->page(pageIndex);
        if (!page) return failed;
        Annotation annot(FPDFPage_GetAnnot(page.get(), index));
        if (!annot) return invalid;
        const int kind = FPDFAnnot_GetSubtype(annot.get());
        if (kind == FPDF_ANNOT_WIDGET || kind == FPDF_ANNOT_XFAWIDGET ||
            kind == FPDF_ANNOT_POPUP || kind == FPDF_ANNOT_UNKNOWN) return unsupported;
        const int flags = FPDFAnnot_GetFlags(annot.get());
        if (flags & immutable || (content && (flags & lockedContents))) return denied;
        return action(page.get(), annot.get(), kind);
    });
}
} // namespace
} // namespace scoop_pdf::editing

using namespace scoop_pdf::editing;

extern "C" {
int64_t scoop_pdf_edit_annotations(Session* s, int pageIndex) {
    return access(s, [&]() -> int64_t {
        auto page = s->page(pageIndex);
        if (!page) return failed;
        const int n = FPDFPage_GetAnnotCount(page.get());
        if (n < 0) return failed;
        if (n > s->itemLimit) return limit;
        for (int i = 0; i < n; ++i) {
            Annotation annot(FPDFPage_GetAnnot(page.get(), i));
            if (!annot) return badDocument;
            AnnotationInfo info{};
            auto status = describeAnnotation(*s, annot.get(), info);
            if (status != ok) return status;
            s->snapshot.annotations.push_back(info);
        }
        return n;
    });
}

AnnotationInfo scoop_pdf_edit_annotation(Session* s, int64_t i) { return s->snapshot.annotations[i]; }
Point scoop_pdf_edit_point(Session* s, int64_t i) { return s->snapshot.points[i]; }
Span scoop_pdf_edit_stroke(Session* s, int64_t i) { return s->snapshot.strokes[i]; }

int64_t scoop_pdf_edit_add_annotation(Session* s, int pageIndex, int kind, Box box, Color color,
                                      double width, FPDF_WIDESTRING text,
                                      const Point* points, int64_t pointCount,
                                      const int64_t* lengths, int64_t strokeCount) {
    return access(s, [&]() -> int64_t {
        if (!supported(kind)) return unsupported;
        auto page = s->page(pageIndex);
        if (!page) return failed;
        const int n = FPDFPage_GetAnnotCount(page.get());
        if (n < 0) return failed;
        if (n >= s->itemLimit || n == INT32_MAX || pointCount > s->itemLimit ||
            strokeCount > s->itemLimit) return limit;
        AnnotationInfo info{};
        info.kind = kind;
        info.box = box;
        info.color = color;
        info.width = width;
        if (pointCount > 0) s->snapshot.points.assign(points, points + pointCount);
        if (markup(kind)) {
            if (pointCount < 4 || pointCount % 4 != 0) return invalid;
            info.quads.count = pointCount / 4;
        }
        if (kind == FPDF_ANNOT_INK) {
            int64_t offset = 0;
            if (strokeCount < 1) return invalid;
            for (int64_t i = 0; i < strokeCount; ++i) {
                if (lengths[i] < 1 || lengths[i] > pointCount - offset) return invalid;
                s->snapshot.strokes.push_back({offset, lengths[i]});
                offset += lengths[i];
            }
            if (offset != pointCount) return invalid;
            info.strokes.count = strokeCount;
        }
        s->changing();
        Annotation annot(FPDFPage_CreateAnnot(page.get(), kind));
        if (!annot || !FPDFAnnot_SetFlags(annot.get(), FPDF_ANNOT_FLAG_PRINT)) return failed;
        if (!FPDFAnnot_SetStringValue(annot.get(), "Contents", text)) return failed;
        if (kind == FPDF_ANNOT_FREETEXT) {
            const FPDF_WCHAR da[] = {'/','H','e','l','v',' ','1','2',' ','T','f',' ','0',' ','g',0};
            if (!FPDFAnnot_SetStringValue(annot.get(), "DA", da)) return failed;
        }
        auto status = writeGeometry(*s, annot.get(), info, false);
        if (status != ok) return status;
        status = applyStyle(*s, annot.get(), info);
        if (status != ok) return status;
        return FPDFPage_GetAnnotIndex(page.get(), annot.get()) == n ? n : failed;
    });
}

int64_t scoop_pdf_edit_annotation_text(Session* s, int page, int index, FPDF_WIDESTRING value,
                                       bool author) {
    return updateAnnotation(s, page, index, true, [&](FPDF_PAGE, FPDF_ANNOTATION annot, int kind) {
        s->changing();
        if (!FPDFAnnot_SetStringValue(annot, author ? "T" : "Contents", value)) return failed;
        if (!author && kind == FPDF_ANNOT_FREETEXT &&
            !FPDFAnnot_SetAP(annot, FPDF_ANNOT_APPEARANCEMODE_NORMAL, nullptr)) return failed;
        return ok;
    });
}

int64_t scoop_pdf_edit_annotation_color(Session* s, int page, int index, Color color) {
    return updateAnnotation(s, page, index, false, [&](FPDF_PAGE, FPDF_ANNOTATION annot, int kind) {
        if (!supported(kind)) return unsupported;
        AnnotationInfo info{};
        auto status = describeAnnotation(*s, annot, info);
        if (status != ok) return status;
        info.color = color;
        s->changing();
        return applyStyle(*s, annot, info);
    });
}

int64_t scoop_pdf_edit_annotation_box(Session* s, int page, int index, Box box) {
    return updateAnnotation(s, page, index, false, [&](FPDF_PAGE, FPDF_ANNOTATION annot, int kind) {
        if (!supported(kind)) return unsupported;
        AnnotationInfo info{};
        auto status = describeAnnotation(*s, annot, info);
        if (status != ok) return status;
        const auto& old = info.box;
        if (!(old.right > old.left && old.top > old.bottom)) return badDocument;
        for (auto& p : s->snapshot.points) {
            const double u = (p.x - old.left) / (old.right - old.left);
            const double v = (p.y - old.bottom) / (old.top - old.bottom);
            p = {box.left + u * (box.right - box.left),
                 box.bottom + v * (box.top - box.bottom)};
            if (!std::isfinite(float(p.x)) || !std::isfinite(float(p.y))) return invalid;
        }
        if ((markup(kind) || kind == FPDF_ANNOT_INK) && info.color.alpha < 0) return unsupported;
        info.box = box;
        s->changing();
        status = writeGeometry(*s, annot, info, true);
        return status == ok ? appearance(*s, annot, info) : status;
    });
}

int64_t scoop_pdf_edit_remove_annotation(Session* s, int page, int index) {
    return updateAnnotation(s, page, index, true, [&](FPDF_PAGE p, FPDF_ANNOTATION annot, int) {
        Annotation popup(FPDFAnnot_GetLinkedAnnot(annot, "Popup"));
        int child = -1;
        if (popup && FPDFAnnot_GetSubtype(popup.get()) == FPDF_ANNOT_POPUP) {
            child = FPDFPage_GetAnnotIndex(p, popup.get());
            if (child >= 0 && (FPDFAnnot_GetFlags(popup.get()) & immutable)) return denied;
        }
        s->changing();
        if (child >= 0) {
            if (!FPDFPage_RemoveAnnot(p, child)) return failed;
            if (child < index) --index;
        }
        return FPDFPage_RemoveAnnot(p, index) ? ok : failed;
    });
}
} // extern "C"
