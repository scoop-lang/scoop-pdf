#include "reader_state.h"
#include <pdfium/fpdf_doc.h>
#include <pdfium/fpdf_annot.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>
#include <vector>

namespace {
using namespace scoop_pdf::reader;
using Bytes = std::vector<unsigned char>;
struct Box { double left, bottom, right, top; };
struct Entry {
    Box bounds;
    double x, y, zoom;
    int32_t page, flags, depth, mode, quads, hidden;
};
struct Record {
    Entry info{};
    Record() { info.page = -1; }
    std::vector<FS_QUADPOINTSF> quads;
    Bytes title;
    Bytes uri;
};
struct Navigation {
    std::vector<Record> rows;
    int64_t remaining;
    explicit Navigation(int64_t budget) : remaining(budget) {}

    template<typename Getter>
    bool read(Bytes& bytes, Getter get) {
        auto size = get(nullptr, 0);
        if (!size) return true;
        if (size > static_cast<uint64_t>(remaining)) return false;
        remaining -= size;
        bytes.resize(size);
        return get(bytes.data(), size) == size && bytes.back() == 0;
    }

    // Only local destinations and URI data cross the boundary. Launch,
    // JavaScript, GoToR and embedded-file actions never trigger a load.
    bool target(FPDF_DOCUMENT doc, Record& row, FPDF_ACTION action, FPDF_DEST dest) {
        if (action) {
            if (FPDFAction_GetType(action) == PDFACTION_URI) {
                return read(row.uri, [&](void* p, unsigned long n) {
                    return FPDFAction_GetURIPath(doc, action, p, n);
                });
            }
            if (FPDFAction_GetType(action) != PDFACTION_GOTO) return true;
            dest = FPDFAction_GetDest(doc, action);
        }
        if (!dest) return true;
        auto& out = row.info;
        out.page = FPDFDest_GetDestPageIndex(doc, dest);
        unsigned long count = 0;
        float values[4]{};
        out.mode = static_cast<int32_t>(FPDFDest_GetView(dest, &count, values));
        float x = 0, y = 0, zoom = 0;
        FPDF_BOOL hasX = 0, hasY = 0, hasZoom = 0;
        if (out.mode == PDFDEST_VIEW_XYZ) {
            FPDFDest_GetLocationInPage(dest, &hasX, &hasY, &hasZoom, &x, &y, &zoom);
        } else if (count == 1 && (out.mode == PDFDEST_VIEW_FITH || out.mode == PDFDEST_VIEW_FITBH)) {
            y = values[0]; hasY = 1;
        } else if (count == 1 && (out.mode == PDFDEST_VIEW_FITV || out.mode == PDFDEST_VIEW_FITBV)) {
            x = values[0]; hasX = 1;
        } else if (count == 4 && out.mode == PDFDEST_VIEW_FITR) {
            x = values[0]; y = values[3]; hasX = hasY = 1;
        }
        if (hasX && std::isfinite(x)) { out.x = x; out.flags |= 1; }
        if (hasY && std::isfinite(y)) { out.y = y; out.flags |= 2; }
        if (hasZoom && std::isfinite(zoom) && zoom > 0) out.zoom = zoom;
        return true;
    }

    bool outline(FPDF_DOCUMENT doc) {
        std::vector<std::pair<FPDF_BOOKMARK, int>> pending;
        std::unordered_set<FPDF_BOOKMARK> seen;
        pending.emplace_back(FPDFBookmark_GetFirstChild(doc, nullptr), 0);
        while (!pending.empty()) {
            auto item = pending.back();
            pending.pop_back();
            auto mark = item.first;
            if (!mark || !seen.insert(mark).second) continue;
            if (seen.size() > 100000 || item.second > 256) return false;
            rows.emplace_back();
            auto& row = rows.back();
            row.info.depth = item.second;
            if (!read(row.title, [&](void* p, unsigned long n) {
                return FPDFBookmark_GetTitle(mark, p, n);
            }) || row.title.size() % 2 != 0) return false;
            if (!target(doc, row, FPDFBookmark_GetAction(mark), FPDFBookmark_GetDest(doc, mark)))
                return false;
            pending.emplace_back(FPDFBookmark_GetNextSibling(doc, mark), item.second);
            pending.emplace_back(FPDFBookmark_GetFirstChild(doc, mark), item.second + 1);
        }
        return true;
    }

    bool links(Document* doc, int index) {
        Page page(doc, index);
        if (!page.page) return false;
        int pos = 0;
        FPDF_LINK link = nullptr;
        while (FPDFLink_Enumerate(page.page, &pos, &link)) {
            if (rows.size() >= 100000) return false;
            FS_RECTF rect{};
            if (!FPDFLink_GetAnnotRect(link, &rect)) continue;
            rows.emplace_back();
            auto& row = rows.back();
            row.info.bounds = {std::min(rect.left, rect.right), std::min(rect.bottom, rect.top),
                               std::max(rect.left, rect.right), std::max(rect.bottom, rect.top)};
            if (auto annot = FPDFLink_GetAnnot(page.page, link)) {
                const auto flags = FPDFAnnot_GetFlags(annot);
                row.info.hidden = flags & (FPDF_ANNOT_FLAG_HIDDEN | FPDF_ANNOT_FLAG_NOVIEW |
                                           FPDF_ANNOT_FLAG_INVISIBLE);
                FPDFPage_CloseAnnot(annot);
            }
            const int count = FPDFLink_CountQuadPoints(link);
            if (count > 0) {
                const int64_t cost = static_cast<int64_t>(count) * sizeof(FS_QUADPOINTSF);
                if (cost > remaining) return false;
                remaining -= cost;
                for (int i = 0; i < count; ++i) {
                    FS_QUADPOINTSF q{};
                    if (FPDFLink_GetQuadPoints(link, i, &q)) row.quads.push_back(q);
                }
                row.info.quads = static_cast<int32_t>(row.quads.size());
            }
            if (!target(doc->handle, row, FPDFLink_GetAction(link), FPDFLink_GetDest(doc->handle, link)))
                return false;
        }
        return true;
    }
};
}  // namespace

extern "C" {
Navigation* scoop_pdf_navigation(Document* doc, int32_t page, int64_t budget) {
    try {
        std::lock_guard<std::mutex> lock(scoop_pdf::gate);
        auto result = std::make_unique<Navigation>(budget);
        if (page < 0 ? result->outline(doc->handle) : result->links(doc, page))
            return result.release();
    } catch (...) {}
    return nullptr;
}
int64_t scoop_pdf_nav_count(Navigation* nav) { return nav->rows.size(); }
Entry scoop_pdf_nav_entry(Navigation* nav, int64_t index) { return nav->rows[index].info; }
FS_QUADPOINTSF scoop_pdf_nav_quad(Navigation* nav, int64_t row, int32_t index) {
    return nav->rows[row].quads[index];
}
int64_t scoop_pdf_nav_string(Navigation* nav, int64_t index, bool uri, void* out, int64_t capacity) {
    const auto& row = nav->rows[index];
    const auto& bytes = uri ? row.uri : row.title;
    if (capacity > 0 && static_cast<uint64_t>(capacity) == bytes.size())
        std::memcpy(out, bytes.data(), bytes.size());
    return static_cast<int64_t>(bytes.size());
}
void scoop_pdf_nav_drop(Navigation* nav) { delete nav; }
}
