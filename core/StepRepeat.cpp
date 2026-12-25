#include "StepRepeat.h"

#include "MupdfContext.h"
#include "PageGeometry.h"
#include "PdfCompare.h"
#include "PdfSeparationEngine.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <future>
#include <locale>
#include <new>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#endif

namespace pdffix {
namespace {

constexpr double kSamePt = 0.005;       // typed millimetres and boxes from a PDF are rounded
constexpr double kInsidePagePt = 0.05;
constexpr double kMinLabelPt = 3;
constexpr double kMaxBleedPt = 50 * 72.0 / 25.4;

std::string mm(double points) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f", points * 25.4 / 72.0);
    std::string out = text;
    while (out.back() == '0') out.pop_back();
    if (out.back() == '.') out.pop_back();
    return out + " mm";
}

bool finite(std::initializer_list<double> values) {
    return std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v); });
}

}  // namespace

bool planStepRepeat(const StepRepeatOptions& o, StepRepeatPlan* plan, std::string* error) {
    const auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    const double width = o.labelPt[2] - o.labelPt[0], height = o.labelPt[3] - o.labelPt[1];
    if (!plan || !finite({o.labelPt[0], o.labelPt[1], width, height, o.gapAcrossPt, o.gapAroundPt, o.repeatPt,
                          o.sideMarginPt, o.bleedPt}) ||
        (o.rotation != 0 && o.rotation != 90 && o.rotation != 180 && o.rotation != 270))
        return fail("Invalid layout settings.");
    if (o.heightFactor != 1 && !(o.heightFactor >= kMinHeightFactor && o.heightFactor < 1))
        return fail("Type the distortion. It must be more than 0% and at most 15%.");
    if (!(width > 0) || !(height > 0)) return fail("Choose the label area first.");
    if (width < kMinLabelPt || height < kMinLabelPt) return fail("The label area is too small.");
    if (o.columns < 1 || o.rows < 1) return fail("A layout needs at least one row and one column.");
    if (o.gapAcrossPt < 0 || o.gapAroundPt < 0 || o.sideMarginPt < 0 || o.bleedPt < 0 || o.repeatPt < 0)
        return fail("Gaps, margin, bleed and repeat cannot be negative.");
    if (o.bleedPt > kMaxBleedPt + kSamePt) return fail("The bleed can be at most " + mm(kMaxBleedPt) + ".");
    if (o.columns > kMaxLayoutCopies / o.rows)
        return fail("A layout can have at most " + std::to_string(kMaxLayoutCopies) + " labels.");

    const bool turned = o.rotation % 180 != 0;
    const double w = turned ? height : width, h = turned ? width : height;
    double gapAround = o.gapAroundPt;
    if (o.repeatPt > 0) {
        gapAround = o.repeatPt / o.rows - h;
        if (gapAround < -kSamePt / o.rows)
            return fail("The repeat is too short for " + std::to_string(o.rows) + (o.rows == 1 ? " row" : " rows") +
                        ". The smallest possible repeat is " + mm(h * o.rows) + ".");
        gapAround = std::max(0.0, gapAround);
    }
    StepRepeatPlan out;
    out.gapAroundPt = gapAround;
    out.pageWidthPt = 2 * o.sideMarginPt + o.columns * w + (o.columns - 1) * o.gapAcrossPt;
    out.pageHeightPt = o.rows * (h + gapAround);
    if (out.pageWidthPt > kMaxLayoutSidePt || out.pageHeightPt > kMaxLayoutSidePt)
        return fail("The layout would be " + mm(out.pageWidthPt) + " x " + mm(out.pageHeightPt) +
                    ". A PDF page can be at most " + mm(kMaxLayoutSidePt) + " long.");

    const double across = std::min(o.bleedPt, o.gapAcrossPt / 2), around = std::min(o.bleedPt, gapAround / 2);
    const double side = std::min(o.bleedPt, o.sideMarginPt);
    const auto note = [&](double room, const char* where) {
        if (room >= o.bleedPt - kSamePt) return;
        out.notes.push_back((room < kSamePt ? "There is no room for bleed "
                                            : "There is room for only " + mm(room) + " of bleed ") + std::string(where) + ".");
    };
    if (o.columns > 1) note(across, "between the columns");
    note(around, "between the rows");
    note(side, "at the left and right edge");

    out.copies.reserve(static_cast<size_t>(o.columns) * o.rows);
    for (int row = 0; row < o.rows; ++row) {
        for (int column = 0; column < o.columns; ++column) {
            StepRepeatPlan::Copy copy;
            copy.row = row;
            copy.column = column;
            const double x = o.sideMarginPt + column * (w + o.gapAcrossPt), y = gapAround / 2 + row * (h + gapAround);
            const double label[4] = {x, y, x + w, y + h};
            std::copy(label, label + 4, copy.labelPt);
            copy.clipPt[0] = x - (column == 0 ? side : across);
            copy.clipPt[1] = y - around;
            copy.clipPt[2] = x + w + (column == o.columns - 1 ? side : across);
            copy.clipPt[3] = y + h + around;
            out.copies.push_back(copy);
        }
    }
    std::string reason;
    if (!planLayoutMarks(o.marks, out.pageWidthPt, out.pageHeightPt, o.sideMarginPt, o.bleedPt, &out.marks, &out.notes, &reason))
        return fail(reason);
    *plan = std::move(out);
    if (error) error->clear();
    return true;
}

#if !PDFFIX_HAVE_MUPDF

bool writeStepRepeat(const std::string&, const std::string&, const StepRepeatOptions&, const pexport::FileStat*,
                     const CancellationToken&, const std::function<void(double)>&, PdfPublishResult* result,
                     std::string* error, const std::shared_ptr<pexport::IFileOps>&) {
    if (result) *result = {};
    if (error) *error = "Step and repeat requires MuPDF.";
    return false;
}

bool checkStepRepeat(const std::string&, const std::string&, const StepRepeatOptions&, const CancellationToken&,
                     const std::function<void(double)>&, std::string* error) {
    if (error) *error = "Step and repeat requires MuPDF.";
    return false;
}

bool findLayoutInks(const std::string&, const StepRepeatOptions&, const CancellationToken&, std::vector<LayoutInk>*,
                    std::string* error) {
    if (error) *error = "Step and repeat requires MuPDF.";
    return false;
}

double recordedHeightFactor(const std::string&, int) { return 1; }

#else

namespace {

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/** Runs MuPDF calls and turns a MuPDF error into a Failure. `f` must not create C++ objects that own anything. */
template <class F>
void guarded(fz_context* ctx, F f) {
    char message[256] = {};
    bool failed = false;
    fz_try(ctx) { f(); }
    fz_catch(ctx) {
        std::snprintf(message, sizeof(message), "%s", fz_convert_error(ctx, nullptr));
        failed = true;
    }
    if (failed) throw Failure(message);
}

struct Matrix {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    /** This one first, then `next`. */
    Matrix then(const Matrix& next) const {
        return {a * next.a + b * next.c, a * next.b + b * next.d, c * next.a + d * next.c, c * next.b + d * next.d,
                e * next.a + f * next.c + next.e, e * next.b + f * next.d + next.f};
    }
    Matrix inverse() const {
        const double det = a * d - b * c;
        return {d / det, -b / det, -c / det, a / det, (c * f - d * e) / det, (b * e - a * f) / det};
    }
    std::pair<double, double> apply(double x, double y) const { return {a * x + c * y + e, b * x + d * y + f}; }
};

/** A PDF, one of its pages, and everything borrowed or made for it. */
struct OpenPdf {
    fz_context* ctx = nullptr;
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    /** From the page's own coordinates to points from the visible page's top-left. */
    Matrix toView;
    double widthPt = 0, heightPt = 0;

    OpenPdf(const std::string& path, int pageIndex) {
        ctx = newMupdfContext(FZ_STORE_DEFAULT);
        if (!ctx) throw Failure("Could not create a MuPDF context.");
        try {
            guarded(ctx, [&] {
                fz_register_document_handlers(ctx);
                doc = pdf_open_document(ctx, path.c_str());
                if (pdf_needs_password(ctx, doc)) fz_throw(ctx, FZ_ERROR_ARGUMENT, "The PDF needs a password.");
                if (pageIndex < 0 || pageIndex >= pdf_count_pages(ctx, doc))
                    fz_throw(ctx, FZ_ERROR_ARGUMENT, "The page does not exist.");
                page = pdf_load_page(ctx, doc, pageIndex);
                fz_rect visible;
                fz_matrix m;
                pdf_page_transform(ctx, page, &visible, &m);
                const fz_rect view = fz_transform_rect(visible, m);
                toView = {m.a, m.b, m.c, m.d, m.e, m.f};  // the visible page starts at 0, 0
                widthPt = view.x1 - view.x0;
                heightPt = view.y1 - view.y0;
            });
        } catch (...) {
            close();
            throw;
        }
    }
    ~OpenPdf() { close(); }
    OpenPdf(const OpenPdf&) = delete;
    OpenPdf& operator=(const OpenPdf&) = delete;

private:
    void close() {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
        if (ctx) fz_drop_context(ctx);
        page = nullptr;
        doc = nullptr;
        ctx = nullptr;
    }
};

/** Points from the visible page's top-left; `corner` 0 = top-left, then clockwise. */
std::pair<double, double> cornerOf(const double rect[4], int corner) {
    corner = (corner % 4 + 4) % 4;
    return {rect[corner == 1 || corner == 2 ? 2 : 0], rect[corner >= 2 ? 3 : 1]};
}

/** From the source page's own coordinates to the new page's (y up). */
Matrix placement(const OpenPdf& source, const StepRepeatOptions& o, const StepRepeatPlan& plan,
                 const StepRepeatPlan::Copy& copy) {
    Matrix turn;  // clockwise with y down
    if (o.rotation == 90) turn = {0, 1, -1, 0, 0, 0};
    if (o.rotation == 180) turn = {-1, 0, 0, -1, 0, 0};
    if (o.rotation == 270) turn = {0, -1, 1, 0, 0, 0};
    return source.toView.then({1, 0, 0, 1, -(o.labelPt[0] + o.labelPt[2]) / 2, -(o.labelPt[1] + o.labelPt[3]) / 2})
        .then(turn)
        .then({1, 0, 0, 1, (copy.labelPt[0] + copy.labelPt[2]) / 2, (copy.labelPt[1] + copy.labelPt[3]) / 2})
        .then({1, 0, 0, -1, 0, plan.pageHeightPt});
}

// ---- what cannot be placed (specification 5.5) ------------------------------------------------------------

/** Gives nested forms without resources those of the page, and refuses what cannot be placed reliably. */
class ResourceWalk {
public:
    explicit ResourceWalk(OpenPdf& pdf) : pdf_(pdf), ctx_(pdf.ctx) {}

    void run() {
        guarded(ctx_, [&] {
            pageResources_ = pdf_dict_get_inheritable(ctx_, pdf_.page->obj, PDF_NAME(Resources));
            if (!pdf_is_dict(ctx_, pageResources_)) pageResources_ = nullptr;
            if (pageResources_ && !pdf_is_indirect(ctx_, pageResources_)) {
                pdf_obj* added = pdf_add_object(ctx_, pdf_.doc, pageResources_);
                fz_try(ctx_) pdf_dict_put(ctx_, pdf_.page->obj, PDF_NAME(Resources), added);
                fz_always(ctx_) pdf_drop_obj(ctx_, added);
                fz_catch(ctx_) fz_rethrow(ctx_);
                pageResources_ = pdf_dict_get(ctx_, pdf_.page->obj, PDF_NAME(Resources));
            }
        });
        if (pageResources_) resources(pageResources_, 0);
        for (pdf_obj* form : borrowing_)
            guarded(ctx_, [&] { pdf_dict_put(ctx_, form, PDF_NAME(Resources), pageResources_); });
    }

private:
    template <class F>
    void each(pdf_obj* dict, pdf_obj* key, F f) {
        int count = 0;
        pdf_obj* entries = nullptr;
        guarded(ctx_, [&] {
            entries = pdf_dict_get(ctx_, dict, key);
            count = pdf_is_dict(ctx_, entries) ? pdf_dict_len(ctx_, entries) : 0;
        });
        for (int i = 0; i < count; ++i) {
            pdf_obj* value = nullptr;
            guarded(ctx_, [&] { value = pdf_dict_get_val(ctx_, entries, i); });
            f(value);
        }
    }
    pdf_obj* get(pdf_obj* dict, pdf_obj* key) {
        pdf_obj* out = nullptr;
        guarded(ctx_, [&] { out = pdf_dict_get(ctx_, dict, key); });
        return out;
    }
    bool isName(pdf_obj* value, pdf_obj* name) {
        bool same = false;
        guarded(ctx_, [&] { same = pdf_name_eq(ctx_, value, name) != 0; });
        return same;
    }
    bool firstVisit(pdf_obj* object) {
        int number = 0;
        guarded(ctx_, [&] { number = pdf_to_num(ctx_, object); });
        return number <= 0 || visited_.insert(number).second;
    }

    void form(pdf_obj* object, bool ofPage, int depth) {
        if (!object || !firstVisit(object)) return;
        if (pdf_obj* own = get(object, PDF_NAME(Resources))) {
            resources(own, depth + 1);
        } else if (ofPage) {
            borrowing_.push_back(object);
        } else {
            throw Failure("Artwork on this page borrows its fonts and colours in a way that programs read differently, "
                          "so it cannot be repeated safely.");
        }
    }

    void resources(pdf_obj* dict, int depth) {
        if (depth > 40) throw Failure("The artwork on this page is nested too deeply.");
        if (!firstVisit(dict)) return;
        const bool ofPage = depth == 0;
        each(dict, PDF_NAME(XObject), [&](pdf_obj* object) {
            if (isName(get(object, PDF_NAME(Subtype)), PDF_NAME(Form))) form(object, ofPage, depth);
        });
        each(dict, PDF_NAME(ExtGState), [&](pdf_obj* state) {
            form(get(get(state, PDF_NAME(SMask)), PDF_NAME(G)), ofPage, depth);
        });
        each(dict, PDF_NAME(Pattern), [&](pdf_obj* pattern) {
            if (!firstVisit(pattern)) return;
            if (pdf_obj* own = get(pattern, PDF_NAME(Resources))) resources(own, depth + 1);
        });
        each(dict, PDF_NAME(Font), [&](pdf_obj* font) {
            if (!isName(get(font, PDF_NAME(Subtype)), PDF_NAME(Type3)) || !firstVisit(font)) return;
            pdf_obj* own = get(font, PDF_NAME(Resources));
            if (!own) throw Failure("A Type 3 font on this page has no resources of its own, so it cannot be repeated safely.");
            resources(own, depth + 1);
        });
    }

    OpenPdf& pdf_;
    fz_context* ctx_;
    pdf_obj* pageResources_ = nullptr;
    std::vector<pdf_obj*> borrowing_;
    std::set<int> visited_;
};

/** Notices tiling patterns that are painted in an area. */
struct PatternFinder {
    fz_device super;
    fz_rect area;
    int found;
};
int findPattern(fz_context* ctx, fz_device* device, fz_rect area, fz_rect, float, float, fz_matrix ctm, int, int) {
    auto* self = reinterpret_cast<PatternFinder*>(device);
    fz_rect painted = fz_transform_rect(area, ctm);
    // The last entry is the tile itself, in the pattern's own coordinates.
    if (device->container_len > 1)
        painted = fz_intersect_rect(painted, device->container[device->container_len - 2].scissor);
    if (!fz_is_empty_rect(fz_intersect_rect(painted, self->area))) self->found = 1;
    (void)ctx;
    return 1;  // the pattern's content is not needed
}

void refuseWhatCannotBePlaced(OpenPdf& pdf, const double area[4]) {
    fz_context* ctx = pdf.ctx;
    const fz_rect box = fz_make_rect(static_cast<float>(area[0]), static_cast<float>(area[1]),
                                     static_cast<float>(area[2]), static_cast<float>(area[3]));
    bool annotation = false, pattern = false, damaged = false;
    guarded(ctx, [&] {
        const auto prints = [&](pdf_annot* annot) {
            const int flags = pdf_annot_flags(ctx, annot);
            if (!(flags & PDF_ANNOT_IS_PRINT) || (flags & (PDF_ANNOT_IS_HIDDEN | PDF_ANNOT_IS_INVISIBLE)) ||
                pdf_annot_type(ctx, annot) == PDF_ANNOT_POPUP)
                return false;
            return !fz_is_empty_rect(fz_intersect_rect(pdf_bound_annot(ctx, annot), box));
        };
        for (pdf_annot* a = pdf_first_annot(ctx, pdf.page); a; a = pdf_next_annot(ctx, a)) annotation |= prints(a);
        for (pdf_annot* a = pdf_first_widget(ctx, pdf.page); a; a = pdf_next_widget(ctx, a)) annotation |= prints(a);

        PatternFinder* finder = fz_new_derived_device(ctx, PatternFinder);
        fz_try(ctx) {
            finder->super.begin_tile = findPattern;
            finder->area = box;
            fz_cookie cookie = {};
            pdf_run_page_contents_with_usage(ctx, pdf.page, &finder->super, fz_identity, "Print", &cookie);
            fz_close_device(ctx, &finder->super);
            pattern = finder->found != 0;
            damaged = cookie.errors + cookie.incomplete > 0;
        }
        fz_always(ctx) fz_drop_device(ctx, &finder->super);
        fz_catch(ctx) fz_rethrow(ctx);
    });
    if (damaged) throw Failure("Part of the page content is damaged and could not be drawn.");
    if (annotation)
        throw Failure("An annotation or form field that prints touches the label. It is not part of the artwork and would be lost.");
    if (pattern) throw Failure("The label contains a repeating pattern. Step and repeat cannot check patterns yet.");
}

void grow(const double label[4], double by, double out[4]) {
    out[0] = label[0] - by;
    out[1] = label[1] - by;
    out[2] = label[2] + by;
    out[3] = label[3] + by;
}

// ---- marks and distortion ---------------------------------------------------------------------------------

/** Where LibreXpress notes in a page that it has been made shorter: PieceInfo, ISO 32000-2, 14.5. */
double recordedFactor(fz_context* ctx, pdf_obj* page) {
    double factor = 1;
    guarded(ctx, [&] {
        pdf_obj* value = pdf_dict_getp(ctx, page, "PieceInfo/LibreXpress/Private/HeightFactor");
        if (pdf_is_number(ctx, value)) factor = pdf_to_real(ctx, value);
    });
    return factor > 0 && factor < 1 ? factor : 1;
}

void recordFactor(fz_context* ctx, pdf_obj* page, double factor) {
    char now[32] = {};
    const std::time_t seconds = std::time(nullptr);
    if (const std::tm* utc = std::gmtime(&seconds)) std::strftime(now, sizeof(now), "D:%Y%m%d%H%M%SZ", utc);
    pdf_dict_puts_drop(ctx, page, "LastModified", pdf_new_text_string(ctx, now));
    pdf_obj* pieces = pdf_dict_put_dict(ctx, page, PDF_NAME(PieceInfo), 1);
    pdf_obj* own = pdf_dict_puts_dict(ctx, pieces, "LibreXpress", 2);
    pdf_dict_puts_drop(ctx, own, "LastModified", pdf_new_text_string(ctx, now));
    pdf_dict_puts_drop(ctx, pdf_dict_put_dict(ctx, own, PDF_NAME(Private), 1), "HeightFactor", pdf_new_real(ctx, static_cast<float>(factor)));
}

/** Marks in process inks lose them in MuPDF when the page blends in another colour space than CMYK. */
bool blendsInCmyk(fz_context* ctx, pdf_obj* page) {
    bool cmyk = true;
    guarded(ctx, [&] {
        pdf_obj* space = pdf_dict_getp(ctx, page, "Group/CS");
        if (!space) return;
        cmyk = pdf_name_eq(ctx, space, PDF_NAME(DeviceCMYK)) ||
               (pdf_name_eq(ctx, pdf_array_get(ctx, space, 0), PDF_NAME(ICCBased)) &&
                pdf_dict_get_int(ctx, pdf_array_get(ctx, space, 1), PDF_NAME(N)) == 4);
    });
    return cmyk;
}

/** The label's own [/Separation /Name ...], or null. Runs inside guarded(). */
pdf_obj* separationNamed(fz_context* ctx, pdf_obj* object, const char* name, std::set<int>* visited, int depth) {
    if (depth > 60) return nullptr;
    if (const int number = pdf_to_num(ctx, object); number > 0 && !visited->insert(number).second) return nullptr;
    if (pdf_is_array(ctx, object)) {
        if (pdf_name_eq(ctx, pdf_array_get(ctx, object, 0), PDF_NAME(Separation)) &&
            std::string_view(pdf_to_name(ctx, pdf_array_get(ctx, object, 1))) == name)
            return object;
        for (int i = 0, n = pdf_array_len(ctx, object); i < n; ++i)
            if (pdf_obj* found = separationNamed(ctx, pdf_array_get(ctx, object, i), name, visited, depth + 1)) return found;
    } else if (pdf_is_dict(ctx, object)) {
        for (int i = 0, n = pdf_dict_len(ctx, object); i < n; ++i) {
            pdf_obj* key = pdf_dict_get_key(ctx, object, i);
            if (pdf_name_eq(ctx, key, PDF_NAME(Parent)) || pdf_name_eq(ctx, key, PDF_NAME(P))) continue;
            if (pdf_obj* found = separationNamed(ctx, pdf_dict_get_val(ctx, object, i), name, visited, depth + 1)) return found;
        }
    }
    return nullptr;
}

/** The resources that layoutMarksDrawing names. Runs inside guarded(). */
void addMarkResources(fz_context* ctx, pdf_document* made, pdf_obj* own, pdf_obj* labelResources,
                      const StepRepeatOptions& o, std::set<int>* visited) {
    pdf_obj* state = pdf_dict_puts_dict(ctx, pdf_dict_put_dict(ctx, own, PDF_NAME(ExtGState), 1), "MarkOverprint", 3);
    pdf_dict_put_bool(ctx, state, PDF_NAME(OP), 1);
    pdf_dict_put_bool(ctx, state, PDF_NAME(op), 1);
    pdf_dict_put_int(ctx, state, PDF_NAME(OPM), 1);
    pdf_obj* spaces = nullptr;
    for (size_t i = 0; i < o.marks.inks.size(); ++i) {
        const auto& ink = o.marks.inks[i];
        if (ink.kind != kInkSpot) continue;
        if (!spaces) spaces = pdf_dict_put_dict(ctx, own, PDF_NAME(ColorSpace), 4);
        char key[24];
        std::snprintf(key, sizeof(key), "MarkInk%d", static_cast<int>(i));
        visited->clear();
        if (pdf_obj* found = separationNamed(ctx, labelResources, ink.name.c_str(), visited, 0)) {
            pdf_dict_puts(ctx, spaces, key, found);
            continue;
        }
        // The label has this ink only as a part of a DeviceN space.
        pdf_obj* space = pdf_new_array(ctx, made, 4);
        pdf_dict_puts_drop(ctx, spaces, key, space);
        pdf_array_push(ctx, space, PDF_NAME(Separation));
        pdf_array_push_name(ctx, space, ink.name.c_str());
        pdf_array_push(ctx, space, PDF_NAME(DeviceRGB));
        pdf_obj* tint = pdf_array_push_dict(ctx, space, 5);
        pdf_dict_put_int(ctx, tint, PDF_NAME(FunctionType), 2);
        pdf_dict_put_int(ctx, tint, PDF_NAME(N), 1);
        pdf_obj* domain = pdf_dict_put_array(ctx, tint, PDF_NAME(Domain), 2);
        pdf_array_push_int(ctx, domain, 0);
        pdf_array_push_int(ctx, domain, 1);
        pdf_obj* paper = pdf_dict_put_array(ctx, tint, PDF_NAME(C0), 3);
        for (int c = 0; c < 3; ++c) pdf_array_push_int(ctx, paper, 1);
        pdf_obj* solid = pdf_dict_put_array(ctx, tint, PDF_NAME(C1), 3);
        for (const float c : {ink.rgb.r, ink.rgb.g, ink.rgb.b}) pdf_array_push_real(ctx, solid, c);
    }
}

// ---- writing (specification 5.4) --------------------------------------------------------------------------

std::string heightChange(double factor) {
    std::string out = "q\n1 0 0 ";
    appendPdfNumber(&out, factor);
    return out + "0 0 cm\n";
}

void buildLayout(const std::string& input, const std::string& staged, const StepRepeatOptions& o,
                 const StepRepeatPlan& plan) {
    OpenPdf source(input, o.pageIndex);
    fz_context* ctx = source.ctx;
    if (o.labelPt[0] < -kInsidePagePt || o.labelPt[1] < -kInsidePagePt || o.labelPt[2] > source.widthPt + kInsidePagePt ||
        o.labelPt[3] > source.heightPt + kInsidePagePt)
        throw Failure("The label area is not completely on the page.");
    double area[4];
    grow(o.labelPt, o.bleedPt, area);
    refuseWhatCannotBePlaced(source, area);
    const double before = recordedFactor(ctx, source.page->obj);
    if (before < 1 && o.heightFactor < 1) {
        char percent[16];
        std::snprintf(percent, sizeof(percent), "%.2f", before * 100);
        throw Failure("This layout is already distorted (" + std::string(percent) + "%). Start from the original label.");
    }
    if (!plan.marks.empty() && !blendsInCmyk(ctx, source.page->obj))
        throw Failure("Marks cannot be added: the page does not blend its colours in CMYK, so they could be lost on some plates.");
    ResourceWalk(source).run();

    std::string drawing;
    if (o.heightFactor < 1) drawing += heightChange(o.heightFactor);
    for (const auto& copy : plan.copies) {
        const Matrix m = placement(source, o, plan, copy);
        drawing += "q\n";
        for (const double v : {copy.clipPt[0], plan.pageHeightPt - copy.clipPt[3], copy.clipPt[2] - copy.clipPt[0],
                               copy.clipPt[3] - copy.clipPt[1]})
            appendPdfNumber(&drawing, v);
        drawing += "re W n\n";
        for (const double v : {m.a, m.b, m.c, m.d, m.e, m.f}) appendPdfNumber(&drawing, v);
        drawing += "cm\n/Label Do\nQ\n";
    }
    drawing += layoutMarksDrawing(plan.marks, o.marks.inks, plan.pageHeightPt);
    if (o.heightFactor < 1) drawing += "Q\n";
    std::set<int> visited;

    const Matrix back = source.toView.inverse();
    const auto p = back.apply(area[0], area[1]), q = back.apply(area[2], area[3]);
    pdf_document* made = nullptr;
    pdf_graft_map* map = nullptr;
    fz_buffer *artwork = nullptr, *part = nullptr, *content = nullptr;
    pdf_obj *resources = nullptr, *label = nullptr, *own = nullptr, *page = nullptr;
    fz_var(made);
    fz_var(map);
    fz_var(artwork);
    fz_var(part);
    fz_var(content);
    fz_var(resources);
    fz_var(label);
    fz_var(own);
    fz_var(page);
    guarded(ctx, [&] {
        fz_try(ctx) {
            made = pdf_create_document(ctx);
            map = pdf_new_graft_map(ctx, made);
            artwork = fz_new_buffer(ctx, 4096);
            pdf_obj* contents = pdf_dict_get(ctx, source.page->obj, PDF_NAME(Contents));
            const bool several = pdf_is_array(ctx, contents) != 0;
            for (int i = 0, n = several ? pdf_array_len(ctx, contents) : 1; contents && i < n; ++i) {
                part = pdf_load_stream(ctx, several ? pdf_array_get(ctx, contents, i) : contents);
                fz_append_buffer(ctx, artwork, part);
                fz_append_byte(ctx, artwork, '\n');  // an operator never continues in the next stream
                fz_drop_buffer(ctx, part);
                part = nullptr;
            }
            if (pdf_obj* from = pdf_dict_get_inheritable(ctx, source.page->obj, PDF_NAME(Resources)))
                resources = pdf_graft_mapped_object(ctx, map, from);
            // Artwork outside the MediaBox was never on the page.
            const fz_rect media = pdf_to_rect(ctx, pdf_dict_get_inheritable(ctx, source.page->obj, PDF_NAME(MediaBox)));
            fz_rect box = fz_make_rect(static_cast<float>(std::min(p.first, q.first)), static_cast<float>(std::min(p.second, q.second)),
                                       static_cast<float>(std::max(p.first, q.first)), static_cast<float>(std::max(p.second, q.second)));
            box = fz_intersect_rect(box, media);
            label = pdf_new_xobject(ctx, made, box, fz_identity, resources, artwork);

            pdf_obj* fromRoot = pdf_dict_get(ctx, pdf_trailer(ctx, source.doc), PDF_NAME(Root));
            pdf_obj* toRoot = pdf_dict_get(ctx, pdf_trailer(ctx, made), PDF_NAME(Root));
            pdf_obj* const kept[] = {PDF_NAME(OCProperties), PDF_NAME(OutputIntents)};
            for (pdf_obj* key : kept)
                if (pdf_obj* value = pdf_dict_get(ctx, fromRoot, key))
                    pdf_dict_put_drop(ctx, toRoot, key, pdf_graft_mapped_object(ctx, map, value));

            own = pdf_new_dict(ctx, made, 1);
            pdf_dict_puts(ctx, pdf_dict_put_dict(ctx, own, PDF_NAME(XObject), 1), "Label", label);
            if (!plan.marks.empty()) addMarkResources(ctx, made, own, resources, o, &visited);
            content = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char*>(drawing.data()), drawing.size());
            const fz_rect sheet = fz_make_rect(0, 0, static_cast<float>(plan.pageWidthPt),
                                               static_cast<float>(plan.pageHeightPt * o.heightFactor));
            page = pdf_add_page(ctx, made, sheet, 0, own, content);
            pdf_dict_put_rect(ctx, page, PDF_NAME(TrimBox), sheet);
            // On the page and not on the form: overprint and blending then work as on the original page.
            if (pdf_obj* group = pdf_dict_get(ctx, source.page->obj, PDF_NAME(Group)))
                pdf_dict_put_drop(ctx, page, PDF_NAME(Group), pdf_graft_mapped_object(ctx, map, group));
            if (before * o.heightFactor < 1) recordFactor(ctx, page, before * o.heightFactor);
            pdf_insert_page(ctx, made, -1, page);
            pdf_write_options options = pdf_default_write_options;
            options.do_garbage = 3;
            options.do_compress = 1;
            pdf_save_document(ctx, made, staged.c_str(), &options);
        }
        fz_always(ctx) {
            pdf_drop_obj(ctx, page);
            pdf_drop_obj(ctx, own);
            pdf_drop_obj(ctx, label);
            pdf_drop_obj(ctx, resources);
            fz_drop_buffer(ctx, content);
            fz_drop_buffer(ctx, part);
            fz_drop_buffer(ctx, artwork);
            pdf_drop_graft_map(ctx, map);
            if (made) fz_drop_document(ctx, &made->super);
        }
        fz_catch(ctx) fz_rethrow(ctx);
    });
}

// ---- checking (specification 5.6) -------------------------------------------------------------------------

std::string where(const StepRepeatPlan::Copy& copy) {
    return "row " + std::to_string(copy.row + 1) + ", column " + std::to_string(copy.column + 1);
}

/** The new page draws one form, once per copy, at the planned places, and nothing else. */
void checkStructure(const std::string& input, const std::string& layout, const StepRepeatOptions& o,
                    const StepRepeatPlan& plan) {
    const OpenPdf source(input, o.pageIndex), made(layout, 0);
    fz_context* ctx = made.ctx;
    std::string drawing;
    bool sound = false;
    const bool marked = !plan.marks.empty();
    const auto spots = std::count_if(o.marks.inks.begin(), o.marks.inks.end(), [](const LayoutInk& ink) { return ink.kind == kInkSpot; });
    const double noted = recordedFactor(source.ctx, source.page->obj) * o.heightFactor;
    fz_buffer* data = nullptr;
    guarded(ctx, [&] {
        pdf_obj* page = made.page->obj;
        pdf_obj* resources = pdf_dict_get(ctx, page, PDF_NAME(Resources));
        pdf_obj* objects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
        sound = pdf_count_pages(ctx, made.doc) == 1 && pdf_dict_len(ctx, resources) == (marked ? (spots ? 3 : 2) : 1) &&
                pdf_dict_len(ctx, objects) == 1 &&
                pdf_name_eq(ctx, pdf_dict_get(ctx, pdf_dict_gets(ctx, objects, "Label"), PDF_NAME(Subtype)), PDF_NAME(Form)) &&
                pdf_dict_get_inheritable_int(ctx, page, PDF_NAME(Rotate)) == 0 && !pdf_dict_get(ctx, page, PDF_NAME(UserUnit)) &&
                !pdf_dict_get(ctx, page, PDF_NAME(Annots));
        if (marked) {
            pdf_obj* states = pdf_dict_get(ctx, resources, PDF_NAME(ExtGState));
            pdf_obj* state = pdf_dict_gets(ctx, states, "MarkOverprint");
            pdf_obj* spaces = pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace));
            sound = sound && pdf_dict_len(ctx, states) == 1 && pdf_dict_len(ctx, state) == 3 &&
                    pdf_dict_get_bool(ctx, state, PDF_NAME(OP)) && pdf_dict_get_bool(ctx, state, PDF_NAME(op)) &&
                    pdf_dict_get_int(ctx, state, PDF_NAME(OPM)) == 1 && pdf_dict_len(ctx, spaces) == static_cast<int>(spots);
        }
        data = pdf_load_stream(ctx, pdf_dict_get(ctx, page, PDF_NAME(Contents)));
    });
    unsigned char* bytes = nullptr;
    const size_t length = fz_buffer_storage(ctx, data, &bytes);
    drawing.assign(reinterpret_cast<const char*>(bytes), length);
    fz_drop_buffer(ctx, data);
    if (!sound || std::abs(made.widthPt - plan.pageWidthPt) > 0.01 ||
        std::abs(made.heightPt - plan.pageHeightPt * o.heightFactor) > 0.01 ||
        std::abs(recordedFactor(ctx, made.page->obj) - noted) > 1e-6)
        throw Failure("The new page is not built as planned.");

    // Around everything: the change of the height. After the labels: the marks, exactly as planned.
    const std::string before = o.heightFactor < 1 ? heightChange(o.heightFactor) : std::string();
    const std::string after = layoutMarksDrawing(plan.marks, o.marks.inks, plan.pageHeightPt) + (before.empty() ? "" : "Q\n");
    while (!after.empty() && !drawing.empty() && drawing.back() != '\n') drawing.pop_back();
    if (drawing.compare(0, before.size(), before) != 0) throw Failure("The new page does not have the planned height.");
    if (drawing.size() < before.size() + after.size() ||
        drawing.compare(drawing.size() - after.size(), after.size(), after) != 0)
        throw Failure("The marks are not drawn as planned.");
    drawing = drawing.substr(before.size(), drawing.size() - before.size() - after.size());

    std::istringstream in(drawing);
    in.imbue(std::locale::classic());
    const auto word = [&](const char* expected) {
        std::string found;
        in >> found;
        return found == expected;
    };
    const Matrix back = source.toView.inverse();
    for (const auto& copy : plan.copies) {
        double clip[4] = {}, m[6] = {};
        bool ok = word("q");
        for (double& v : clip) in >> v;
        ok = ok && word("re") && word("W") && word("n");
        for (double& v : m) in >> v;
        ok = ok && word("cm") && word("/Label") && word("Do") && word("Q") && in.good();
        const auto near = [](double a, double b) { return std::abs(a - b) < 0.01; };
        ok = ok && near(clip[0], copy.clipPt[0]) && near(plan.pageHeightPt - clip[1], copy.clipPt[3]) &&
             near(clip[0] + clip[2], copy.clipPt[2]) && near(plan.pageHeightPt - clip[1] - clip[3], copy.clipPt[1]);
        // Three corners of the original label fix the place, size, direction and handedness of the copy.
        for (int corner = 0; corner < 3 && ok; ++corner) {
            const auto view = cornerOf(o.labelPt, corner);
            const auto own = back.apply(view.first, view.second);
            const auto placed = Matrix{m[0], m[1], m[2], m[3], m[4], m[5]}.apply(own.first, own.second);
            const auto expected = cornerOf(copy.labelPt, corner + o.rotation / 90);
            ok = near(placed.first, expected.first) && near(plan.pageHeightPt - placed.second, expected.second);
        }
        if (!ok) throw Failure("The label in " + where(copy) + " is missing or in the wrong place.");
    }
    std::string rest;
    if (in >> rest) throw Failure("The new page contains more than the planned labels.");
}

constexpr double kCheckPpi = 300;
constexpr int kAllowedLevels = 2;
constexpr int kEdgePx = 2;       // where a copy is cut off
constexpr int kTilePx = 3000;
constexpr int kMinRasterPx = 64;  // extractRegion enlarges anything smaller

/** Shows only the label with its bleed, as far as the page has any, turned clockwise by `rotation`. */
void showLabel(PdfSeparationEngine& engine, const StepRepeatOptions& o, int rotation, double area[4]) {
    PageGeometry geometry;
    std::string error;
    if (!engine.pageGeometry(o.pageIndex, &geometry, &error) || !geometry.available)
        throw Failure("The page size could not be read.");
    grow(o.labelPt, o.bleedPt, area);
    for (int i = 0; i < 2; ++i) {
        area[i] = std::max<double>(area[i], geometry.media[i]);
        area[i + 2] = std::min<double>(area[i + 2], geometry.media[i + 2]);
    }
    const float shown[4] = {static_cast<float>(area[0]), static_cast<float>(area[1]), static_cast<float>(area[2]),
                            static_cast<float>(area[3])};
    if (!engine.showOnlyArea(o.pageIndex, shown, rotation, &error)) throw Failure(error);
}

/** The inks that print in the label and its bleed. */
std::vector<LayoutInk> inksOfLabel(const std::string& input, const StepRepeatOptions& o, const CancellationToken& cancel) {
    PdfSeparationEngine engine;
    std::string error;
    if (!engine.loadDocument(input, &error)) throw Failure(error);
    double area[4];
    showLabel(engine, o, 0, area);
    std::vector<LayoutInk> all;
    std::vector<bool> prints;
    PageSeparation tile;
    const double width = area[2] - area[0], height = area[3] - area[1], step = kTilePx * 72 / kCheckPpi;
    for (double y = 0; y < height - 0.01; y += step) {
        for (double x = 0; x < width - 0.01; x += step) {
            if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
            int contentErrors = 0;
            if (!engine.extractRegionKeepingPage(o.pageIndex, static_cast<float>(x), static_cast<float>(y),
                                                 static_cast<float>(std::min(width, x + step)),
                                                 static_cast<float>(std::min(height, y + step)),
                                                 static_cast<float>(kCheckPpi / 72), &tile, &error, RenderUsage::Print, &contentErrors))
                throw Failure(error);
            if (contentErrors > 0) throw Failure("Part of the page content is damaged and could not be drawn.");
            if (all.empty()) {
                for (const auto& plane : tile.planes) all.push_back({plane.kind, plane.name, plane.rgb});
                prints.assign(all.size(), false);
            }
            for (size_t i = 0; i < all.size() && i < tile.planes.size(); ++i)
                if (!prints[i])
                    prints[i] = std::any_of(tile.planes[i].pixels.begin(), tile.planes[i].pixels.end(),
                                            [](std::uint8_t v) { return v > kAllowedLevels; });
        }
    }
    std::vector<LayoutInk> out;
    for (size_t i = 0; i < all.size(); ++i)
        if (prints[i]) out.push_back(all[i]);
    return out;
}

/** The mark alone, drawn from the plan and not from the PDF: 0 = nothing, 255 = its full strength. */
std::vector<std::uint8_t> drawMark(const LayoutMark& mark, double x0, double y0, int width, int height, double sx, double sy) {
    fz_context* ctx = newMupdfContext(1 << 20);
    if (!ctx) throw Failure("Could not create a MuPDF context.");
    std::vector<std::uint8_t> out(static_cast<size_t>(width) * height);
    fz_pixmap* picture = nullptr;
    fz_device* device = nullptr;
    fz_path* path = nullptr;
    fz_stroke_state* stroke = nullptr;
    fz_var(picture);
    fz_var(device);
    fz_var(path);
    fz_var(stroke);
    std::string problem;
    try {
        guarded(ctx, [&] {
            fz_try(ctx) {
                picture = fz_new_pixmap(ctx, fz_device_gray(ctx), width, height, nullptr, 0);
                fz_clear_pixmap_with_value(ctx, picture, 255);
                device = fz_new_draw_device(ctx, fz_identity, picture);
                path = fz_new_path(ctx);
                const double* at = mark.path.xy.data();
                const auto next = [&] { return static_cast<float>(*at++); };
                for (const char what : mark.path.steps) {
                    float p[6] = {};
                    for (int i = 0, n = what == 'c' ? 6 : what == 'h' ? 0 : 2; i < n; ++i) p[i] = next();
                    if (what == 'm') fz_moveto(ctx, path, p[0], p[1]);
                    if (what == 'l') fz_lineto(ctx, path, p[0], p[1]);
                    if (what == 'c') fz_curveto(ctx, path, p[0], p[1], p[2], p[3], p[4], p[5]);
                    if (what == 'h') fz_closepath(ctx, path);
                }
                const fz_matrix view = fz_concat(fz_translate(static_cast<float>(-x0), static_cast<float>(-y0)),
                                                 fz_scale(static_cast<float>(sx), static_cast<float>(sy)));
                const float black = 0;
                if (mark.linePt > 0) {
                    stroke = fz_new_stroke_state(ctx);
                    stroke->linewidth = static_cast<float>(mark.linePt);
                    fz_stroke_path(ctx, device, path, stroke, view, fz_device_gray(ctx), &black, 1, fz_default_color_params);
                } else {
                    fz_fill_path(ctx, device, path, 0, view, fz_device_gray(ctx), &black, 1, fz_default_color_params);
                }
                fz_close_device(ctx, device);
                for (int y = 0; y < height; ++y)
                    for (int x = 0; x < width; ++x)
                        out[static_cast<size_t>(y) * width + x] =
                            static_cast<std::uint8_t>(255 - picture->samples[static_cast<ptrdiff_t>(y) * picture->stride + x]);
            }
            fz_always(ctx) {
                fz_drop_stroke_state(ctx, stroke);
                fz_drop_path(ctx, path);
                fz_drop_device(ctx, device);
                fz_drop_pixmap(ctx, picture);
            }
            fz_catch(ctx) fz_rethrow(ctx);
        });
    } catch (const Failure& failure) {
        problem = failure.what();
    }
    fz_drop_context(ctx);
    if (!problem.empty()) throw Failure(problem);
    return out;
}

/** Every mark prints in its inks, at its strength, and in no other ink. */
void checkMarks(PdfSeparationEngine& layout, const StepRepeatOptions& o, const StepRepeatPlan& plan, const CancellationToken& cancel) {
    constexpr double kMarkPpi = 600, kAround = kLayoutMarkClearPt * 0.8;  // less than the distance to anything else
    for (const auto& mark : plan.marks) {
        if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
        double area[4];
        grow(mark.rectPt, kAround, area);
        const double shorter = std::min(area[2] - area[0], area[3] - area[1]);
        const double scale = std::max(kMarkPpi / 72, (kMinRasterPx + 2) / shorter);
        const int width = static_cast<int>(std::ceil((area[2] - area[0]) * scale)), height = static_cast<int>(std::ceil((area[3] - area[1]) * scale));
        PageSeparation found;
        std::string error;
        int contentErrors = 0;
        const double f = o.heightFactor;
        if (!layout.extractRegionKeepingPage(0, static_cast<float>(area[0]), static_cast<float>(area[1] * f),
                                             static_cast<float>(area[0] + width / scale), static_cast<float>((area[1] + height / scale) * f),
                                             static_cast<float>(scale), &found, &error, RenderUsage::Print, &contentErrors, 1 / f))
            throw Failure(error);
        const char* const names[] = {"A register mark", "An ink name", "An ink patch", "The text line"};
        const std::string what = names[static_cast<int>(mark.kind)];
        if (contentErrors > 0 || found.widthPx != width || found.heightPx != height) throw Failure(what + " could not be checked.");
        const auto shape = drawMark(mark, area[0], area[1], width, height, scale, scale);
        PageSeparation expected = found;
        for (auto& plane : expected.planes) std::fill(plane.pixels.begin(), plane.pixels.end(), std::uint8_t{0});
        for (const int i : mark.inks) {
            const auto& ink = o.marks.inks[static_cast<size_t>(i)];
            const auto plane = std::find_if(expected.planes.begin(), expected.planes.end(), [&](const InkPlane& candidate) {
                return LayoutInk{candidate.kind, candidate.name, {}} == ink;
            });
            if (plane == expected.planes.end()) throw Failure(what + " does not print in " + layoutInkTitle(ink) + ".");
            for (size_t p = 0; p < shape.size(); ++p)
                plane->pixels[p] = static_cast<std::uint8_t>(std::lround(shape[p] * mark.tintPercent / 100.0));
        }
        PlateComparer comparer(width, height, kAllowedLevels);
        PageCompareResult result;
        if (!comparer.addTile(found, expected, 0, 0, {0, 0, width, height}, &error)) throw Failure(error);
        comparer.finish(static_cast<float>(width / scale), static_cast<float>(height / scale), &result);
        if (result.state != PageCompareResult::State::NoDifferenceFound) {
            std::string list;
            for (const auto& ink : result.changedInks) list += (list.empty() ? " (" : ", ") + ink.ink;
            for (const auto* inks : {&result.addedInks, &result.removedInks})
                for (const auto& ink : *inks) list += (list.empty() ? " (" : ", ") + ink;
            throw Failure(what + " would not print as planned" + (list.empty() ? "" : list + ")") + ".");
        }
    }
}

void checkPlates(const std::string& input, const std::string& layout, const StepRepeatOptions& o,
                 const StepRepeatPlan& plan, const CancellationToken& cancel, const std::function<void(double)>& progress) {
    const auto stopIfCancelled = [&] {
        if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
    };
    PdfSeparationEngine original;
    std::string error;
    if (!original.loadDocument(input, &error)) throw Failure(error);
    // One reader per thread. Few enough of them for a computer with little free memory.
    const size_t readers = plan.copies.size() < 8 ? 1 : std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, 4);
    std::vector<std::unique_ptr<PdfSeparationEngine>> made;
    for (size_t i = 0; i < readers; ++i) {
        made.push_back(std::make_unique<PdfSeparationEngine>());
        if (!made.back()->loadDocument(layout, &error)) throw Failure("The new PDF cannot be opened: " + error);
    }
    double area[4];
    showLabel(original, o, o.rotation, area);
    // A distorted page is drawn higher by the same factor: the two cancel out, and nothing else changes in the check.
    const double f = o.heightFactor;
    // How far the area reaches beyond the label on each side of a placed copy: left, top, right, bottom.
    const double beyond[4] = {o.labelPt[0] - area[0], o.labelPt[1] - area[1], area[2] - o.labelPt[2], area[3] - o.labelPt[3]};
    double placed[4];
    for (int side = 0; side < 4; ++side) placed[(side + o.rotation / 90) % 4] = beyond[side];

    const auto& first = plan.copies.front().labelPt;
    const double widthPt = first[2] - first[0] + placed[0] + placed[2], heightPt = first[3] - first[1] + placed[1] + placed[3];
    // The label alone has kMinRasterPx: at the edge of the new page a copy can be without its bleed.
    double scale = std::max(kCheckPpi / 72, (kMinRasterPx + 2) / std::min(first[2] - first[0], first[3] - first[1]));
    // Half a pixel could be rounded one way here and the other way in extractRegion.
    const auto halfway = [&](double lengthPt) {
        const double pixels = lengthPt * scale;
        return std::abs(pixels - std::floor(pixels) - 0.5) < 0.05;
    };
    for (int i = 0; i < 2000 && (halfway(widthPt) || halfway(heightPt)); ++i) scale *= 1.0001;
    const int width = static_cast<int>(std::lround(widthPt * scale)), height = static_cast<int>(std::lround(heightPt * scale));
    const double sx = width / widthPt, sy = height / heightPt;
    const auto edge = [](int index, int count, int pixels) {
        return static_cast<int>(static_cast<long long>(pixels) * index / count);
    };
    const int across = (width - 1) / (kTilePx - 2) + 1, down = (height - 1) / (kTilePx - 2) + 1;
    PageSeparation expected;
    const auto draw = [&](PdfSeparationEngine& engine, int page, double x, double y, int w, int h, double factor, PageSeparation* out) {
        int contentErrors = 0;
        std::string error;
        if (!engine.extractRegionKeepingPage(page, static_cast<float>(x), static_cast<float>(y * factor),
                                             static_cast<float>(x + w / sx), static_cast<float>((y + h / sy) * factor),
                                             static_cast<float>(scale), out, &error, RenderUsage::Print, &contentErrors, 1 / factor))
            throw Failure(error);
        if (contentErrors > 0) throw Failure("Part of the page content is damaged and could not be drawn.");
        if (out->widthPx != w || out->heightPx != h) throw Failure("The label was not drawn at the requested resolution.");
    };
    /** Compares some copies with the label on a pixel grid that starts `shift` pixels further. */
    const auto compare = [&](const std::vector<size_t>& copies, double shift, double from, double to) {
        const int gridWidth = shift > 0 ? width - 1 : width, gridHeight = shift > 0 ? height - 1 : height;
        std::vector<PlateComparer> comparers(copies.size(), PlateComparer(gridWidth, gridHeight, kAllowedLevels));
        const double steps = static_cast<double>(across) * down * static_cast<double>(copies.size());
        double done = 0;
        for (int row = 0; row < down; ++row) {
            for (int column = 0; column < across; ++column) {
                const PlateComparer::Rect core{edge(column, across, gridWidth), edge(row, down, gridHeight),
                                               edge(column + 1, across, gridWidth), edge(row + 1, down, gridHeight)};
                const int x0 = std::max(0, core.x0 - 1), y0 = std::max(0, core.y0 - 1);  // the pixel rule looks one pixel further
                const int w = std::min(gridWidth, core.x1 + 1) - x0, h = std::min(gridHeight, core.y1 + 1) - y0;
                stopIfCancelled();
                draw(original, o.pageIndex, (x0 + shift) / sx, (y0 + shift) / sy, w, h, 1, &expected);
                std::atomic<size_t> next{0}, finished{0};
                const auto checkCopy = [&](PdfSeparationEngine& reader, size_t i) {
                    const auto& copy = plan.copies[copies[i]];
                    const double left = copy.labelPt[0] - placed[0] + shift / sx, top = copy.labelPt[1] - placed[1] + shift / sy;
                    PlateComparer::Rect part{
                        std::max(core.x0, static_cast<int>(std::ceil(std::max(0.0, copy.clipPt[0] - left) * sx)) + kEdgePx),
                        std::max(core.y0, static_cast<int>(std::ceil(std::max(0.0, copy.clipPt[1] - top) * sy)) + kEdgePx),
                        std::min(core.x1, static_cast<int>(std::floor(std::min(widthPt, copy.clipPt[2] - left) * sx)) - kEdgePx),
                        std::min(core.y1, static_cast<int>(std::floor(std::min(heightPt, copy.clipPt[3] - top) * sy)) - kEdgePx)};
                    if (part.x0 < part.x1 && part.y0 < part.y1) {
                        // A part of the area can lie beyond the new page. Its place in the pixel grid must not move.
                        const int cutLeft = std::max(0, static_cast<int>(std::ceil(-(left + x0 / sx) * sx)));
                        const int cutTop = std::max(0, static_cast<int>(std::ceil(-(top + y0 / sy) * sy)));
                        const int cutRight = std::max(0, static_cast<int>(std::ceil((left + (x0 + w) / sx - plan.pageWidthPt) * sx - 1e-3)));
                        const int cutBottom = std::max(0, static_cast<int>(std::ceil((top + (y0 + h) / sy - plan.pageHeightPt) * sy - 1e-3)));
                        const PageSeparation* reference = &expected;
                        PageSeparation cropped;
                        const int cw = w - cutLeft - cutRight, ch = h - cutTop - cutBottom;
                        if (cutLeft || cutTop || cutRight || cutBottom) {
                            cropped.widthPx = cw;
                            cropped.heightPx = ch;
                            for (const auto& plane : expected.planes) {
                                InkPlane smaller;
                                smaller.kind = plane.kind;
                                smaller.name = plane.name;
                                smaller.rgb = plane.rgb;
                                smaller.pixels.reserve(static_cast<size_t>(cw) * ch);
                                for (int y = 0; y < ch; ++y) {
                                    const auto from = plane.pixels.begin() + static_cast<ptrdiff_t>(y + cutTop) * w + cutLeft;
                                    smaller.pixels.insert(smaller.pixels.end(), from, from + cw);
                                }
                                cropped.planes.push_back(std::move(smaller));
                            }
                            reference = &cropped;
                        }
                        PageSeparation found;
                        std::string error;
                        draw(reader, 0, left + (x0 + cutLeft) / sx, top + (y0 + cutTop) / sy, cw, ch, f, &found);
                        if (!comparers[i].addTile(found, *reference, x0 + cutLeft, y0 + cutTop, part, &error)) throw Failure(error);
                    }
                };
                const auto work = [&](size_t reader) {
                    for (size_t i = next++; i < copies.size(); i = next++) {
                        try {
                            stopIfCancelled();
                            checkCopy(*made[reader], i);
                        } catch (...) {
                            next = copies.size();  // the others stop too
                            throw;
                        }
                        ++finished;
                        if (reader == 0 && progress) progress(from + (to - from) * (done + static_cast<double>(finished)) / steps);
                    }
                };
                std::vector<std::future<void>> others;
                for (size_t i = 1; i < made.size() && i < copies.size(); ++i) others.push_back(std::async(std::launch::async, work, i));
                work(0);
                for (auto& other : others) other.get();
                done += static_cast<double>(copies.size());
            }
        }
        std::vector<PageCompareResult> results(copies.size());
        for (size_t i = 0; i < copies.size(); ++i)
            comparers[i].finish(static_cast<float>(gridWidth / sx), static_cast<float>(gridHeight / sy), &results[i]);
        return results;
    };
    std::vector<size_t> copies(plan.copies.size());
    for (size_t i = 0; i < copies.size(); ++i) copies[i] = i;
    const auto results = compare(copies, 0, 0, 0.85);
    // MuPDF puts small letters on quarters of a pixel. A letter that is exactly between two of them can fall to the other
    // side far from the page's corner. On another grid it does not, but a real difference is still there.
    std::vector<size_t> doubtful;
    for (const size_t i : copies)
        if (results[i].state != PageCompareResult::State::NoDifferenceFound) doubtful.push_back(i);
    const auto again = doubtful.empty() ? std::vector<PageCompareResult>() : compare(doubtful, 0.4, 0.85, 0.9);
    for (size_t i = 0; i < doubtful.size(); ++i) {
        const auto &a = results[doubtful[i]], &b = again[i];
        bool real = !a.addedInks.empty() || !a.removedInks.empty() || a.moreAreas || b.moreAreas;
        const double near = 3 / scale;
        for (const auto& one : a.areas)
            for (const auto& other : b.areas)
                real |= one.x0Pt < other.x1Pt + near && other.x0Pt < one.x1Pt + near && one.y0Pt < other.y1Pt + near &&
                        other.y0Pt < one.y1Pt + near;
        if (!real) continue;
        std::vector<std::string> inks = a.addedInks;
        inks.insert(inks.end(), a.removedInks.begin(), a.removedInks.end());
        for (const auto& ink : a.changedInks) inks.push_back(ink.ink);
        std::string list;
        for (const auto& ink : inks) list += (list.empty() ? "" : ", ") + ink;
        throw Failure("The label in " + where(plan.copies[doubtful[i]]) + " would not print like the original (" + list + ").");
    }

    checkMarks(*made.front(), o, plan, cancel);

    // Nothing else prints between the copies.
    PageSeparation found;
    const auto blank = [&](double x0, double y0, double x1, double y1) {
        const double inset = kEdgePx / scale, chunk = kTilePx / scale;
        x0 += x0 > 0 ? inset : 0;
        y0 += y0 > 0 ? inset : 0;
        x1 -= x1 < plan.pageWidthPt ? inset : 0;
        y1 -= y1 < plan.pageHeightPt ? inset : 0;
        for (double y = y0; y1 - y > 1 / scale; y += chunk) {
            for (double x = x0; x1 - x > 1 / scale; x += chunk) {
                stopIfCancelled();
                int contentErrors = 0;
                if (!made.front()->extractRegionKeepingPage(0, static_cast<float>(x), static_cast<float>(y * f),
                                                   static_cast<float>(std::min(x1, x + chunk)),
                                                   static_cast<float>(std::min(y1, y + chunk) * f), static_cast<float>(scale),
                                                   &found, &error, RenderUsage::Print, &contentErrors, 1 / f))
                    throw Failure(error);
                const double px = (std::min(x1, x + chunk) - x) / found.widthPx, py = (std::min(y1, y + chunk) - y) / found.heightPx;
                const auto isMark = [&](double atX, double atY) {
                    return std::any_of(plan.marks.begin(), plan.marks.end(), [&](const LayoutMark& mark) {
                        const auto& r = mark.rectPt;
                        return atX > r[0] - inset && atX < r[2] + inset && atY > r[1] - inset && atY < r[3] + inset;
                    });
                };
                for (const auto& plane : found.planes)
                    for (size_t i = 0; i < plane.pixels.size(); ++i)
                        if (plane.pixels[i] > kAllowedLevels &&
                            !isMark(x + (i % found.widthPx + 0.5) * px, y + (i / found.widthPx + 0.5) * py))
                            throw Failure("Artwork would print between the labels.");
            }
        }
    };
    double from = 0;
    for (int column = 0; column <= o.columns; ++column) {
        const bool last = column == o.columns;
        blank(from, 0, last ? plan.pageWidthPt : plan.copies[static_cast<size_t>(column)].clipPt[0], plan.pageHeightPt);
        if (!last) from = plan.copies[static_cast<size_t>(column)].clipPt[2];
    }
    from = 0;
    for (int row = 0; row <= o.rows; ++row) {
        const bool last = row == o.rows;
        const size_t index = static_cast<size_t>(row) * o.columns;
        blank(0, from, plan.pageWidthPt, last ? plan.pageHeightPt : plan.copies[index].clipPt[1]);
        if (!last) from = plan.copies[index].clipPt[3];
    }
    if (progress) progress(1);
}

/** Runs `f`; false with its message when it throws. */
template <class F>
bool attempt(std::string* error, F f) {
    try {
        f();
        return true;
    } catch (const std::bad_alloc&) {
        if (error) *error = "Not enough memory.";
    } catch (const std::exception& failure) {
        if (error) *error = failure.what();
    }
    return false;
}

}  // namespace

bool checkStepRepeat(const std::string& input, const std::string& layout, const StepRepeatOptions& options,
                     const CancellationToken& cancel, const std::function<void(double)>& progress, std::string* error) {
    StepRepeatPlan plan;
    if (!planStepRepeat(options, &plan, error)) return false;
    return attempt(error, [&] {
        checkStructure(input, layout, options, plan);
        checkPlates(input, layout, options, plan, cancel, progress);
    });
}

bool findLayoutInks(const std::string& input, const StepRepeatOptions& options, const CancellationToken& cancel,
                    std::vector<LayoutInk>* inks, std::string* error) {
    return attempt(error, [&] {
        const double w = options.labelPt[2] - options.labelPt[0], h = options.labelPt[3] - options.labelPt[1];
        if (!(w >= kMinLabelPt) || !(h >= kMinLabelPt)) throw Failure("Choose the label area first.");
        *inks = inksOfLabel(input, options, cancel);
    });
}

double recordedHeightFactor(const std::string& input, int pageIndex) {
    double factor = 1;
    attempt(nullptr, [&] {
        const OpenPdf pdf(input, pageIndex);
        factor = recordedFactor(pdf.ctx, pdf.page->obj);
    });
    return factor;
}

bool writeStepRepeat(const std::string& input, const std::string& output, const StepRepeatOptions& options,
                     const pexport::FileStat* expectedSource, const CancellationToken& cancel,
                     const std::function<void(double)>& progress, PdfPublishResult* result, std::string* error,
                     const std::shared_ptr<pexport::IFileOps>& fileOps) {
    if (result) *result = {};
    StepRepeatPlan plan;
    std::string message;
    if (!planStepRepeat(options, &plan, &message)) {
        if (result) {
            result->status = PdfPublishStatus::InvalidInput;
            result->error = message;
        }
        if (error) *error = message;
        return false;
    }
    return publishVerifiedPdf(
        input, output, "step-repeat", expectedSource, cancel, fileOps,
        [&](const std::string& staged, std::string* reason) {
            return attempt(reason, [&] {
                PdfSeparationEngine engine;
                std::string problem;
                std::vector<std::string> warnings;
                if (!engine.loadDocument(input, &problem)) throw Failure(problem);
                if (!engine.detectUnsupportedVisibility(options.pageIndex, &warnings, &problem))
                    throw Failure(problem.empty() ? "The layers could not be checked." : problem);
                if (!warnings.empty()) throw Failure(warnings.front());
                engine.closeDocument();
                if (!plan.marks.empty()) {
                    const auto inks = inksOfLabel(input, options, cancel);
                    for (const auto& ink : options.marks.inks)
                        if (std::find(inks.begin(), inks.end(), ink) == inks.end())
                            throw Failure("The marks use " + layoutInkTitle(ink) + ", which does not print in the label.");
                }
                buildLayout(input, staged, options, plan);
            });
        },
        [&](const std::string& staged, std::string* reason) {
            return checkStepRepeat(input, staged, options, cancel, progress, reason);
        },
        result, error);
}

#endif

}  // namespace pdffix
