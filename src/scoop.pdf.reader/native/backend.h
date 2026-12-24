#pragma once

#include <cstdint>
#include <mutex>
#include <pdfium/fpdfview.h>

namespace scoop_pdf {
// PDFium has process-wide state. Never enter managed code or do network I/O
// under this mutex. initialize() is called with the lock already held.
extern std::mutex gate;
void initialize();
void drawWidgets(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_BITMAP bitmap,
                 const FS_MATRIX& transform);
}  // namespace scoop_pdf
