#pragma once

// fpdfview.h includes windows.h. Keep Win32 min/max macros out of all
// reader, editing and navigation translation units before the first include.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#endif

#include <cstdint>
#include <mutex>
#include <pdfium/fpdfview.h>

namespace scoop_pdf {
// PDFium has process-wide state. Never enter managed code or do network I/O
// under this mutex. initialize() is called with the lock already held.
extern std::mutex gate;
void initialize();
bool drawWidgets(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_BITMAP bitmap,
                 const FS_MATRIX& transform, bool printing);
}  // namespace scoop_pdf
