#pragma once

// A minimal, private import table for PDFium's public C ABI. All supported
// hosts use a single 64-bit calling convention. No PDFium internals, allocator
// state, or C++ types cross the boundary. See scripts/pdfium.lock.json.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif
#endif

namespace {
using Handle = void*;
struct FileAccess {
    unsigned long length;
    int (*read)(void*, unsigned long, unsigned char*, unsigned long);
    void* user;
};
struct Matrix { float a, b, c, d, e, f; };
struct Rect { float left, top, right, bottom; };
static_assert(sizeof(void*) == 8, "Reader supports 64-bit desktop targets");

#if defined(_WIN32)
using Library = HMODULE;
Library openLibrary(int32_t& reason) {
    wchar_t buffer[32768];
    const auto n = GetEnvironmentVariableW(L"SCOOP_PDFIUM_LIBRARY", buffer, 32768);
    std::wstring path;
    if (n) {
        if (n >= 32768 || n < 3 || buffer[1] != L':' ||
            (buffer[2] != L'\\' && buffer[2] != L'/')) {
            reason = -3;
            return nullptr;
        }
        path.assign(buffer, n);
    } else {
        const auto len = GetModuleFileNameW(nullptr, buffer, 32768);
        if (!len || len >= 32768) return nullptr;
        path.assign(buffer, len);
        const auto slash = path.find_last_of(L"\\/");
        if (slash == std::wstring::npos) return nullptr;
        path.resize(slash + 1);
        path += L"pdfium.dll";
    }
    return LoadLibraryExW(path.c_str(), nullptr,
                          LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
}
auto symbol(Library lib, const char* name) { return GetProcAddress(lib, name); }
void unload(Library lib) { FreeLibrary(lib); }
#else
using Library = void*;
Library openLibrary(int32_t& reason) {
    std::string path;
    const char* explicitPath = std::getenv("SCOOP_PDFIUM_LIBRARY");
    if (explicitPath && *explicitPath) {
        if (*explicitPath != '/') {
            reason = -3;
            return nullptr;
        }
        path = explicitPath;
    } else {
        char buffer[16384];
#if defined(__APPLE__)
        uint32_t size = sizeof(buffer);
        if (_NSGetExecutablePath(buffer, &size) != 0) return nullptr;
        path = buffer;
        const auto* filename = "libpdfium.dylib";
#else
        const auto size = readlink("/proc/self/exe", buffer, sizeof(buffer));
        if (size <= 0 || static_cast<size_t>(size) == sizeof(buffer)) return nullptr;
        path.assign(buffer, static_cast<size_t>(size));
        const auto* filename = "libpdfium.so";
#endif
        const auto slash = path.find_last_of('/');
        if (slash == std::string::npos || path.front() != '/') return nullptr;
        path.resize(slash + 1);
        path += filename;
    }
    return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
}
auto symbol(Library lib, const char* name) { return dlsym(lib, name); }
void unload(Library lib) { dlclose(lib); }
#endif

#define PDF_FUNCTIONS(F) \
    F(void, FPDF_InitLibrary, ()) \
    F(void, FPDF_DestroyLibrary, ()) \
    F(Handle, FPDF_LoadMemDocument64, (const void*, size_t, const char*)) \
    F(Handle, FPDF_LoadCustomDocument, (FileAccess*, const char*)) \
    F(void, FPDF_CloseDocument, (Handle)) \
    F(unsigned long, FPDF_GetLastError, ()) \
    F(int, FPDF_GetPageCount, (Handle)) \
    F(unsigned long, FPDF_GetDocPermissions, (Handle)) \
    F(unsigned long, FPDF_GetMetaText, (Handle, const char*, void*, unsigned long)) \
    F(Handle, FPDF_LoadPage, (Handle, int)) \
    F(void, FPDF_ClosePage, (Handle)) \
    F(float, FPDF_GetPageWidthF, (Handle)) \
    F(float, FPDF_GetPageHeightF, (Handle)) \
    F(int, FPDF_GetPageBoundingBox, (Handle, Rect*)) \
    F(int, FPDFPage_GetMediaBox, (Handle, float*, float*, float*, float*)) \
    F(int, FPDFPage_GetCropBox, (Handle, float*, float*, float*, float*)) \
    F(int, FPDFPage_GetRotation, (Handle)) \
    F(Handle, FPDFBitmap_CreateEx, (int, int, int, void*, int)) \
    F(void, FPDFBitmap_Destroy, (Handle)) \
    F(void, FPDF_RenderPageBitmapWithMatrix, (Handle, Handle, const Matrix*, const Rect*, int)) \
    F(Handle, FPDFText_LoadPage, (Handle)) \
    F(void, FPDFText_ClosePage, (Handle)) \
    F(int, FPDFText_CountChars, (Handle)) \
    F(unsigned int, FPDFText_GetUnicode, (Handle, int)) \
    F(int, FPDFText_IsGenerated, (Handle, int)) \
    F(int, FPDFText_HasUnicodeMapError, (Handle, int)) \
    F(int, FPDFText_GetCharBox, (Handle, int, double*, double*, double*, double*)) \
    F(int, FPDFText_GetMatrix, (Handle, int, Matrix*)) \
    F(int, FPDFText_GetCharOrigin, (Handle, int, double*, double*))

// The gate is constructed before and destroyed after the loaded runtime.
std::mutex gate;
struct Backend {
    Library library = nullptr;
#define DECLARE(ret, name, args) ret (*name) args = nullptr;
    PDF_FUNCTIONS(DECLARE)
#undef DECLARE

    bool ensure(int32_t& reason) {
        if (library) return true;
        Library candidate = openLibrary(reason);
        if (!candidate) return false;
#define RESOLVE(ret, name, args) \
        name = reinterpret_cast<decltype(name)>(symbol(candidate, #name)); \
        if (!name) { reason = -4; unload(candidate); return false; }
        PDF_FUNCTIONS(RESOLVE)
#undef RESOLVE
        library = candidate;
        FPDF_InitLibrary();
        return true;
    }

    ~Backend() {
        std::lock_guard<std::mutex> lock(gate);
        if (library) {
            FPDF_DestroyLibrary();
            unload(library);
        }
    }
};
#undef PDF_FUNCTIONS

// PDFium documents are thread-affine in Scoop. Separate owner threads still
// share one lock. Never call a managed function while it is held.
Backend api;
}
