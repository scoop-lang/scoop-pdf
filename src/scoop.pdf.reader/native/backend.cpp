#include "backend.h"

namespace scoop_pdf {
std::mutex gate;

namespace {
struct Library {
    Library() { FPDF_InitLibrary(); }
    ~Library() { FPDF_DestroyLibrary(); }
};
}  // namespace

void initialize() {
    static Library library;
}
}  // namespace scoop_pdf
