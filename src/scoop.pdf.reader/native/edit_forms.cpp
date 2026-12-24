#include "edit.h"

namespace scoop_pdf::editing {
namespace {

// This host is intentionally synchronous and has no JS, timers or actions.
// PDFium retains the callback table until ExitFormFillEnvironment. It must
// see BeforeClosePage while the FPDF_PAGE is still alive.
struct FormView : FPDF_FORMFILLINFO {
    const FPDF_PAGE page;
    const int index;
    FPDF_FORMHANDLE form;

    FormView(FPDF_DOCUMENT doc, FPDF_PAGE p, int i)
        : FPDF_FORMFILLINFO{}, page(p), index(i) {
        version = 1;
        FFI_GetPage = [](FPDF_FORMFILLINFO* info, FPDF_DOCUMENT, int number) -> FPDF_PAGE {
            auto* view = static_cast<FormView*>(info);
            return number == view->index ? view->page : nullptr;
        };
        FFI_GetCurrentPage = [](FPDF_FORMFILLINFO* info, FPDF_DOCUMENT) {
            return static_cast<FormView*>(info)->page;
        };
        FFI_GetRotation = [](FPDF_FORMFILLINFO*, FPDF_PAGE p) { return FPDFPage_GetRotation(p); };
        form = FPDFDOC_InitFormFillEnvironment(doc, this);
        if (form) FORM_OnAfterLoadPage(page, form);
    }
    FormView(const FormView&) = delete;
    FormView& operator=(const FormView&) = delete;

    ~FormView() {
        if (!form) return;
        FORM_OnBeforeClosePage(page, form);
        FPDFDOC_ExitFormFillEnvironment(form);
    }
};

Status readField(Session& s, FormView& view, int index, FPDF_ANNOTATION annot) {
    auto form = view.form;
    Field field{};
    FS_RECTF rect;
    if (!FPDFAnnot_GetRect(annot, &rect)) return failed;
    field.box = boxOf(rect);
    field.index = index;
    field.kind = FPDFAnnot_GetFormFieldType(form, annot);
    if (field.kind < 0) return ok; // Orphan widget without an AcroForm field.
    field.flags = FPDFAnnot_GetFormFieldFlags(form, annot);
    field.checked = FPDFAnnot_IsChecked(form, annot);
    auto read = [&](Span& span, auto query) {
        return s.readText(span, [&](FPDF_WCHAR* buf, unsigned long n) {
            return query(form, annot, buf, n);
        }, true);
    };
    auto status = read(field.name, FPDFAnnot_GetFormFieldName);
    if (status != ok) return status;
    status = read(field.value, FPDFAnnot_GetFormFieldValue);
    if (status != ok) return status;
    if (field.kind == FPDF_FORMFIELD_CHECKBOX || field.kind == FPDF_FORMFIELD_RADIOBUTTON) {
        status = read(field.exportValue, FPDFAnnot_GetFormFieldExportValue);
        if (status != ok) return status;
    }
    if (field.kind == FPDF_FORMFIELD_COMBOBOX || field.kind == FPDF_FORMFIELD_LISTBOX) {
        const int count = FPDFAnnot_GetOptionCount(form, annot);
        auto& choices = s.snapshot.choices;
        if (count < 0) return badDocument;
        if (count > s.itemLimit - static_cast<int64_t>(choices.size())) return limit;
        field.options = {static_cast<int64_t>(choices.size()), count};
        for (int i = 0; i < count; ++i) {
            Choice choice{};
            status = s.readText(choice.label, [&](FPDF_WCHAR* buf, unsigned long n) {
                return FPDFAnnot_GetOptionLabel(form, annot, i, buf, n);
            });
            if (status != ok) return status;
            choice.selected = FPDFAnnot_IsOptionSelected(form, annot, i);
            choices.push_back(choice);
        }
    }
    s.snapshot.fields.push_back(field);
    return ok;
}

// PDFium's multiline text control stores CRLF. Compare logical line
// breaks, but reject every truncated or otherwise rewritten character.
bool matchesFieldValue(const FPDF_WCHAR* input, int64_t n,
                       const FPDF_WCHAR* output, int64_t m, bool multiline) {
    auto next = [multiline](const FPDF_WCHAR* text, int64_t size, int64_t& at) {
        FPDF_WCHAR value = text[at++];
        if (multiline && value == '\r') {
            if (at < size && text[at] == '\n') ++at;
            return static_cast<FPDF_WCHAR>('\n');
        }
        return value;
    };
    int64_t i = 0, j = 0;
    while (i < n && j < m) {
        if (next(input, n, i) != next(output, m, j)) return false;
    }
    return i == n && j == m;
}

struct Control {
    Session& session;
    FormView& view;
    FPDF_ANNOTATION annot;
    int kind, flags;

    bool focus() {
        session.changing();
        return FORM_SetFocusedAnnot(view.form, annot);
    }
    bool commit() const { return FORM_ForceToKillFocus(view.form); }
};

template<class Update>
int64_t updateField(Session* s, int pageIndex, int index, Update update) {
    return access(s, [&]() -> Status {
        if (FPDF_GetFormType(s->doc.get()) != FORMTYPE_ACRO_FORM) return unsupported;
        auto page = s->page(pageIndex);
        if (!page) return failed;
        FormView view(s->doc.get(), page.get(), pageIndex);
        if (!view.form) return failed;
        Annotation annot(FPDFPage_GetAnnot(page.get(), index));
        if (!annot || FPDFAnnot_GetSubtype(annot.get()) != FPDF_ANNOT_WIDGET) return invalid;
        const int kind = FPDFAnnot_GetFormFieldType(view.form, annot.get());
        const int flags = FPDFAnnot_GetFormFieldFlags(view.form, annot.get());
        if (flags < 0 || kind <= 0) return unsupported;
        if (flags & FPDF_FORMFLAG_READONLY) return denied;
        Control control{*s, view, annot.get(), kind, flags};
        return update(control);
    });
}

} // namespace
} // namespace scoop_pdf::editing

using namespace scoop_pdf::editing;

extern "C" {
int64_t scoop_pdf_edit_fields(Session* s, int pageIndex) {
    return access(s, [&]() -> int64_t {
        const int type = FPDF_GetFormType(s->doc.get());
        if (type == FORMTYPE_NONE) return 0;
        if (type != FORMTYPE_ACRO_FORM) return unsupported;
        auto page = s->page(pageIndex);
        if (!page) return failed;
        const int n = FPDFPage_GetAnnotCount(page.get());
        if (n < 0) return failed;
        if (n > s->itemLimit) return limit;
        FormView view(s->doc.get(), page.get(), pageIndex);
        if (!view.form) return failed;
        for (int i = 0; i < n; ++i) {
            Annotation annot(FPDFPage_GetAnnot(page.get(), i));
            if (!annot || FPDFAnnot_GetSubtype(annot.get()) != FPDF_ANNOT_WIDGET) continue;
            auto status = readField(*s, view, i, annot.get());
            if (status != ok) return status;
        }
        return static_cast<int64_t>(s->snapshot.fields.size());
    });
}

Field scoop_pdf_edit_field(Session* s, int64_t i) { return s->snapshot.fields[i]; }
Choice scoop_pdf_edit_choice(Session* s, int64_t i) { return s->snapshot.choices[i]; }

int64_t scoop_pdf_edit_fill(Session* s, int page, int index, FPDF_WIDESTRING value, int64_t n) {
    return updateField(s, page, index, [&](Control& c) -> Status {
        if (c.kind != FPDF_FORMFIELD_TEXTFIELD &&
            !(c.kind == FPDF_FORMFIELD_COMBOBOX && (c.flags & FPDF_FORMFLAG_CHOICE_EDIT)))
            return unsupported;
        if (!c.focus()) return failed;
        FORM_SelectAllText(c.view.form, c.view.page);
        FORM_ReplaceSelection(c.view.form, c.view.page, value);
        if (!c.commit()) return failed;
        Span result{};
        const auto status = s->readText(result, [&](FPDF_WCHAR* buf, unsigned long bytes) {
            return FPDFAnnot_GetFormFieldValue(c.view.form, c.annot, buf, bytes);
        });
        if (status != ok) return status;
        const auto* actual = s->snapshot.strings.data() + result.offset;
        const bool multiline = (c.flags & FPDF_FORMFLAG_TEXT_MULTILINE) != 0;
        return matchesFieldValue(value, n, actual, result.count, multiline) ? ok : unsupported;
    });
}

int64_t scoop_pdf_edit_check(Session* s, int page, int index, bool checked) {
    return updateField(s, page, index, [&](Control& c) -> Status {
        if (c.kind != FPDF_FORMFIELD_CHECKBOX && c.kind != FPDF_FORMFIELD_RADIOBUTTON)
            return unsupported;
        auto state = [&]() -> bool { return FPDFAnnot_IsChecked(c.view.form, c.annot); };
        if (state() == checked) return ok;
        // Radio groups change by selecting a sibling, not by clearing a button.
        if (c.kind == FPDF_FORMFIELD_RADIOBUTTON && !checked) return unsupported;
        if (!c.focus() || !FORM_OnChar(c.view.form, c.view.page, 32, 0) || !c.commit()) return failed;
        return state() == checked ? ok : unsupported;
    });
}

int64_t scoop_pdf_edit_select(Session* s, int page, int index, const int* indices, int64_t n) {
    return updateField(s, page, index, [&](Control& c) -> Status {
        if (c.kind != FPDF_FORMFIELD_COMBOBOX && c.kind != FPDF_FORMFIELD_LISTBOX)
            return unsupported;
        auto form = c.view.form;
        const int count = FPDFAnnot_GetOptionCount(form, c.annot);
        if (count < 0) return badDocument;
        if (count > s->itemLimit) return limit;
        const bool multi = c.kind == FPDF_FORMFIELD_LISTBOX &&
                           (c.flags & FPDF_FORMFLAG_CHOICE_MULTI_SELECT);
        if (n < 0 || n > count || (!multi && n != 1)) return invalid;
        std::vector<bool> selected(count);
        for (int64_t i = 0; i < n; ++i) {
            int next = indices[i];
            if (next < 0 || next >= count || selected[next]) return invalid;
            selected[next] = true;
        }
        if (!c.focus()) return failed;
        for (int i = 0; i < count; ++i) {
            if (!multi && !selected[i]) continue;
            if (!!FORM_IsIndexSelected(form, c.view.page, i) != selected[i] &&
                !FORM_SetIndexSelected(form, c.view.page, i, selected[i])) return failed;
        }
        if (!c.commit()) return failed;
        for (int i = 0; i < count; ++i) {
            if (!!FPDFAnnot_IsOptionSelected(form, c.annot, i) != selected[i]) return unsupported;
        }
        return ok;
    });
}
} // extern "C"

namespace {
// FFLDraw paints screen widgets even when its caller passes FPDF_PRINTING.
// Temporarily select printable widgets under the PDFium gate. Revert their
// in-memory flags before the page is released, including on allocation failure.
struct PrintWidgets {
    struct Change {
        Annotation widget;
        int flags;
    };
    std::vector<Change> changes;

    bool select(FPDF_PAGE page) {
        const int count = FPDFPage_GetAnnotCount(page);
        if (count < 0) return false;
        for (int i = 0; i < count; ++i) {
            Annotation widget(FPDFPage_GetAnnot(page, i));
            if (!widget) return false;
            if (FPDFAnnot_GetSubtype(widget.get()) != FPDF_ANNOT_WIDGET) continue;
            const int flags = FPDFAnnot_GetFlags(widget.get());
            if (flags < 0) return false;
            const int visible = (flags & FPDF_ANNOT_FLAG_PRINT)
                ? (flags & ~FPDF_ANNOT_FLAG_NOVIEW) : (flags | FPDF_ANNOT_FLAG_HIDDEN);
            if (flags == visible) continue;
            changes.push_back({std::move(widget), flags});
            if (!FPDFAnnot_SetFlags(changes.back().widget.get(), visible)) return false;
        }
        return true;
    }

    ~PrintWidgets() {
        for (auto& change : changes)
            FPDFAnnot_SetFlags(change.widget.get(), change.flags);
    }
};
}  // namespace

bool scoop_pdf::drawWidgets(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_BITMAP bitmap,
                            const FS_MATRIX& transform, bool printing) {
    const int type = FPDF_GetFormType(doc);
    if (type != FORMTYPE_ACRO_FORM) return !printing || type == FORMTYPE_NONE;
    // FFLDraw accepts an integer viewport and a quarter turn. Transform
    // already-rotated page corners, preserving negative offsets for tiles.
    const double w = FPDF_GetPageWidthF(page), h = FPDF_GetPageHeightF(page);
    const double a = transform.a * w, b = transform.b * w;
    const double c = transform.c * h, d = transform.d * h;
    const double x = transform.e + std::min(a, 0.) + std::min(c, 0.);
    const double y = transform.f + std::min(b, 0.) + std::min(d, 0.);
    const double width = std::abs(a) + std::abs(c), height = std::abs(b) + std::abs(d);
    constexpr double bound = INT32_MAX / 2;
    if (!(std::abs(x) <= bound && std::abs(y) <= bound &&
          width > 0 && width <= bound && height > 0 && height <= bound)) return !printing;
    const int turn = a > 0 ? 0 : b > 0 ? 1 : a < 0 ? 2 : 3;
    try {
        PrintWidgets selection;
        if (printing && !selection.select(page)) return false;
        FormView view(doc, page, -1);
        if (!view.form) return !printing;
        FPDF_FFLDraw(view.form, bitmap, page, std::lround(x), std::lround(y),
                     std::max(1L, std::lround(width)), std::max(1L, std::lround(height)),
                     turn, printing ? FPDF_PRINTING : 0);
        return true;
    } catch (...) {
        return false;
    }
}
