#pragma once

// What StepRepeat.cpp, Imposition.cpp and GangLayoutPdf.cpp share to put pages into a new PDF and to check it. Internal: needs MuPDF.
// Specification: docs/prepress/STEP_REPEAT_SPEC.md 5.4 to 5.6.

#include "Cancellation.h"
#include "LayoutMarks.h"
#include "MupdfContext.h"
#include "PdfCompare.h"
#include "PdfSeparationEngine.h"

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <future>
#include <initializer_list>
#include <map>
#include <new>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace pdffix::layoutpdf {

inline constexpr double kCheckPpi = 300;
inline constexpr int kAllowedLevels = 2;
inline constexpr int kEdgePx = 2;       // where artwork is cut off
inline constexpr int kTilePx = 3000;
inline constexpr int kMinRasterPx = 64;  // extractRegion enlarges anything smaller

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

    /** With `shared` the PDF uses that context, which must outlive it. */
    OpenPdf(const std::string& path, int pageIndex, fz_context* shared = nullptr) : ownsContext_(!shared) {
        ctx = shared ? shared : newMupdfContext(FZ_STORE_DEFAULT);
        if (!ctx) throw Failure("Could not create a MuPDF context.");
        try {
            guarded(ctx, [&] {
                fz_register_document_handlers(ctx);
                doc = pdf_open_document(ctx, path.c_str());
                if (pdf_needs_password(ctx, doc)) fz_throw(ctx, FZ_ERROR_ARGUMENT, "The PDF needs a password.");
            });
            show(pageIndex);
        } catch (...) {
            close();
            throw;
        }
    }
    /** Goes to another page. Changes already made to the PDF in memory stay. */
    void show(int pageIndex) {
        guarded(ctx, [&] {
            if (page) fz_drop_page(ctx, &page->super);
            page = nullptr;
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
    }
    ~OpenPdf() { close(); }
    OpenPdf(const OpenPdf&) = delete;
    OpenPdf& operator=(const OpenPdf&) = delete;

private:
    void close() {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
        if (ctx && ownsContext_) fz_drop_context(ctx);
        page = nullptr;
        doc = nullptr;
        ctx = nullptr;
    }
    bool ownsContext_ = true;
};

/** Points from the visible page's top-left; `corner` 0 = top-left, then clockwise. */
inline std::pair<double, double> cornerOf(const double rect[4], int corner) {
    corner = (corner % 4 + 4) % 4;
    return {rect[corner == 1 || corner == 2 ? 2 : 0], rect[corner >= 2 ? 3 : 1]};
}

/** Resources that nested forms were given: the form's object number and that of the resources. */
using LentResources = std::map<int, int>;

/**
 * Gives nested forms without resources those of the page, and refuses what cannot be placed reliably.
 * Several pages of one PDF can share such a form, and each lends it its own resources. With `lent`, run() returns false
 * without changing anything when another page has already lent the form different ones.
 */
class ResourceWalk {
public:
    explicit ResourceWalk(OpenPdf& pdf, LentResources* lent = nullptr) : pdf_(pdf), ctx_(pdf.ctx), lent_(lent) {}

    bool run() {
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
            pageResourcesNumber_ = pdf_to_num(ctx_, pageResources_);
        });
        if (pageResources_) resources(pageResources_, 0);
        if (conflict_) return false;
        for (pdf_obj* form : borrowing_) {
            int number = 0;
            guarded(ctx_, [&] {
                number = pdf_to_num(ctx_, form);
                pdf_dict_put(ctx_, form, PDF_NAME(Resources), pageResources_);
            });
            if (lent_ && number > 0) (*lent_)[number] = pageResourcesNumber_;
        }
        return true;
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
        if (lent_) {
            int number = 0;
            guarded(ctx_, [&] { number = pdf_to_num(ctx_, object); });
            const auto lent = lent_->find(number);
            if (lent != lent_->end()) {
                conflict_ |= !ofPage || lent->second != pageResourcesNumber_;
                return;
            }
        }
        if (pdf_obj* own = get(object, PDF_NAME(Resources))) {
            resources(own, depth + 1);
        } else if (ofPage) {
            borrowing_.push_back(object);
        } else {
            throw Failure("Artwork on this page borrows its fonts and colours in a way that programs read differently, "
                          "so it cannot be placed safely.");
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
            if (!own) throw Failure("A Type 3 font on this page has no resources of its own, so it cannot be placed safely.");
            resources(own, depth + 1);
        });
    }

    OpenPdf& pdf_;
    fz_context* ctx_;
    LentResources* lent_ = nullptr;
    pdf_obj* pageResources_ = nullptr;
    int pageResourcesNumber_ = 0;
    bool conflict_ = false;
    std::vector<pdf_obj*> borrowing_;
    std::set<int> visited_;
};

/** Notices tiling patterns that are painted in an area. */
struct PatternFinder {
    fz_device super;
    fz_rect area;
    int found;
};
inline int findPattern(fz_context* ctx, fz_device* device, fz_rect area, fz_rect, float, float, fz_matrix ctm, int, int) {
    auto* self = reinterpret_cast<PatternFinder*>(device);
    fz_rect painted = fz_transform_rect(area, ctm);
    // The last entry is the tile itself, in the pattern's own coordinates.
    if (device->container_len > 1)
        painted = fz_intersect_rect(painted, device->container[device->container_len - 2].scissor);
    if (!fz_is_empty_rect(fz_intersect_rect(painted, self->area))) self->found = 1;
    (void)ctx;
    return 1;  // the pattern's content is not needed
}

struct Obstacles {
    bool annotation = false, pattern = false, damaged = false;
};

/** What prints in `area` but is not in the page content, tiling patterns there, and unreadable content. */
inline Obstacles findObstacles(OpenPdf& pdf, const double area[4]) {
    fz_context* ctx = pdf.ctx;
    const fz_rect box = fz_make_rect(static_cast<float>(area[0]), static_cast<float>(area[1]),
                                     static_cast<float>(area[2]), static_cast<float>(area[3]));
    Obstacles out;
    guarded(ctx, [&] {
        const auto prints = [&](pdf_annot* annot) {
            const int flags = pdf_annot_flags(ctx, annot);
            if (!(flags & PDF_ANNOT_IS_PRINT) || (flags & (PDF_ANNOT_IS_HIDDEN | PDF_ANNOT_IS_INVISIBLE)) ||
                pdf_annot_type(ctx, annot) == PDF_ANNOT_POPUP)
                return false;
            return !fz_is_empty_rect(fz_intersect_rect(pdf_bound_annot(ctx, annot), box));
        };
        for (pdf_annot* a = pdf_first_annot(ctx, pdf.page); a; a = pdf_next_annot(ctx, a)) out.annotation |= prints(a);
        for (pdf_annot* a = pdf_first_widget(ctx, pdf.page); a; a = pdf_next_widget(ctx, a)) out.annotation |= prints(a);

        PatternFinder* finder = fz_new_derived_device(ctx, PatternFinder);
        fz_try(ctx) {
            finder->super.begin_tile = findPattern;
            finder->area = box;
            fz_cookie cookie = {};
            pdf_run_page_contents_with_usage(ctx, pdf.page, &finder->super, fz_identity, "Print", &cookie);
            fz_close_device(ctx, &finder->super);
            out.pattern = finder->found != 0;
            out.damaged = cookie.errors + cookie.incomplete > 0;
        }
        fz_always(ctx) fz_drop_device(ctx, &finder->super);
        fz_catch(ctx) fz_rethrow(ctx);
    });
    return out;
}

inline void grow(const double label[4], double by, double out[4]) {
    out[0] = label[0] - by;
    out[1] = label[1] - by;
    out[2] = label[2] + by;
    out[3] = label[3] + by;
}

/** Where LibreXpress notes in a page that it has been made shorter: PieceInfo, ISO 32000-2, 14.5. */
inline double recordedFactor(fz_context* ctx, pdf_obj* page) {
    double factor = 1;
    guarded(ctx, [&] {
        pdf_obj* value = pdf_dict_getp(ctx, page, "PieceInfo/LibreXpress/Private/HeightFactor");
        if (pdf_is_number(ctx, value)) factor = pdf_to_real(ctx, value);
    });
    return factor > 0 && factor < 1 ? factor : 1;
}

inline bool sameFilePath(const std::string& a, const std::string& b) {
    std::error_code ec;
    const auto pa = std::filesystem::weakly_canonical(std::filesystem::u8path(a), ec);
    if (ec) return a == b;
    const auto pb = std::filesystem::weakly_canonical(std::filesystem::u8path(b), ec);
    if (ec) return a == b;
    return pa == pb;
}

/** Marks in process inks lose them in MuPDF when the page blends in another colour space than CMYK. */
inline bool blendsInCmyk(fz_context* ctx, pdf_obj* page) {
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
inline pdf_obj* separationNamed(fz_context* ctx, pdf_obj* object, const char* name, std::set<int>* visited, int depth) {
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

/** The resources that layoutMarksDrawing names. An ink is taken from the first `artwork` resources that have it. Runs inside guarded(). */
inline void addMarkResources(fz_context* ctx, pdf_document* made, pdf_obj* own, const std::vector<pdf_obj*>& artwork,
                             const std::vector<LayoutInk>& inks, std::set<int>* visited) {
    pdf_obj* state = pdf_dict_puts_dict(ctx, pdf_dict_put_dict(ctx, own, PDF_NAME(ExtGState), 1), "MarkOverprint", 3);
    pdf_dict_put_bool(ctx, state, PDF_NAME(OP), 1);
    pdf_dict_put_bool(ctx, state, PDF_NAME(op), 1);
    pdf_dict_put_int(ctx, state, PDF_NAME(OPM), 1);
    pdf_obj* spaces = nullptr;
    for (size_t i = 0; i < inks.size(); ++i) {
        const auto& ink = inks[i];
        if (ink.kind != kInkSpot) continue;
        if (!spaces) spaces = pdf_dict_put_dict(ctx, own, PDF_NAME(ColorSpace), 4);
        char key[24];
        std::snprintf(key, sizeof(key), "MarkInk%d", static_cast<int>(i));
        pdf_obj* found = nullptr;
        for (size_t r = 0; r < artwork.size() && !found; ++r) {
            visited->clear();
            if (artwork[r]) found = separationNamed(ctx, artwork[r], ink.name.c_str(), visited, 0);
        }
        if (found) {
            pdf_dict_puts(ctx, spaces, key, found);
            continue;
        }
        // The artwork has this ink only as a part of a DeviceN space.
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

/** The mark alone, drawn from the plan and not from the PDF: 0 = nothing, 255 = its full strength. */
inline std::vector<std::uint8_t> drawMark(const LayoutMark& mark, double x0, double y0, int width, int height, double sx, double sy) {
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
inline void checkLayoutMarks(PdfSeparationEngine& layout, int page, const std::vector<LayoutMark>& marks,
                             const std::vector<LayoutInk>& inks, double heightFactor, const CancellationToken& cancel) {
    constexpr double kMarkPpi = 600;
    for (const auto& mark : marks) {
        if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
        double area[4];
        // Less than the distance to anything else. Two crop marks can be as close as the width of their lines. A few
        // pixels around them are needed, because the comparison looks at the neighbours of each pixel.
        grow(mark.rectPt, mark.kind == LayoutMark::Kind::Crop ? mark.linePt / 16 : kLayoutMarkClearPt * 0.8, area);
        if (mark.kind == LayoutMark::Kind::Crop) {
            // The bleed of a page may touch the end of a crop mark, so 0.1 mm at both ends is not looked at here. The
            // caller compares the drawn coordinates.
            const int along = area[2] - area[0] > area[3] - area[1] ? 0 : 1;
            area[along] = mark.rectPt[along] + 0.3;
            area[along + 2] = mark.rectPt[along + 2] - 0.3;
        }
        const double shorter = std::min(area[2] - area[0], area[3] - area[1]);
        const double scale = std::max(kMarkPpi / 72, (kMinRasterPx + 2) / shorter);
        const int width = static_cast<int>(std::ceil((area[2] - area[0]) * scale)), height = static_cast<int>(std::ceil((area[3] - area[1]) * scale));
        PageSeparation found;
        std::string error;
        int contentErrors = 0;
        const double f = heightFactor;
        if (!layout.extractRegionKeepingPage(page, static_cast<float>(area[0]), static_cast<float>(area[1] * f),
                                             static_cast<float>(area[0] + width / scale), static_cast<float>((area[1] + height / scale) * f),
                                             static_cast<float>(scale), &found, &error, RenderUsage::Print, &contentErrors, 1 / f))
            throw Failure(error);
        const char* const names[] = {"A register mark", "An ink name", "An ink patch", "The text line", "A crop mark"};
        const std::string what = names[static_cast<int>(mark.kind)];
        if (contentErrors > 0 || found.widthPx != width || found.heightPx != height) throw Failure(what + " could not be checked.");
        const auto shape = drawMark(mark, area[0], area[1], width, height, scale, scale);
        PageSeparation expected = found;
        for (auto& plane : expected.planes) std::fill(plane.pixels.begin(), plane.pixels.end(), std::uint8_t{0});
        for (const int i : mark.inks) {
            const auto& ink = inks[static_cast<size_t>(i)];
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

inline void stopIfCancelled(const CancellationToken& cancel) {
    if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
}

/**
 * From a page's own coordinates to a new page's (y up). The rectangle `from` of the source view is put on `to`, turned
 * clockwise by `rotation` and scaled.
 */
inline Matrix placeMatrix(const Matrix& toView, const double from[4], const double to[4], int rotation, double s, double pageHeightPt) {
    Matrix turn = {s, 0, 0, s, 0, 0};  // clockwise with y down
    if (rotation == 90) turn = {0, s, -s, 0, 0, 0};
    if (rotation == 180) turn = {-s, 0, 0, -s, 0, 0};
    if (rotation == 270) turn = {0, -s, s, 0, 0, 0};
    return toView.then({1, 0, 0, 1, -(from[0] + from[2]) / 2, -(from[1] + from[3]) / 2})
        .then(turn)
        .then({1, 0, 0, 1, (to[0] + to[2]) / 2, (to[1] + to[3]) / 2})
        .then({1, 0, 0, -1, 0, pageHeightPt});
}

/** Calls `f(worker, i)` for every i. The first exception stops all. `done` is called on this thread. */
template <class F, class D>
void inParallel(size_t count, size_t workers, F f, D done) {
    std::atomic<size_t> next{0}, finished{0};
    const auto work = [&](size_t worker) {
        for (size_t i = next++; i < count; i = next++) {
            try {
                f(worker, i);
            } catch (...) {
                next = count;
                throw;
            }
            ++finished;
            if (worker == 0) done(static_cast<double>(finished) / static_cast<double>(count));
        }
    };
    std::vector<std::future<void>> others;
    for (size_t i = 1; i < workers && i < count; ++i) others.push_back(std::async(std::launch::async, work, i));
    work(0);
    for (auto& other : others) other.get();
}

inline size_t workersFor(size_t count) {
    return count < 4 ? 1 : std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, 4);
}

/** Drops a MuPDF object at the end of the block. */
template <class T, void (*drop)(fz_context*, T*)>
struct Owned {
    fz_context* ctx;
    T* value = nullptr;
    explicit Owned(fz_context* context) : ctx(context) {}
    ~Owned() { drop(ctx, value); }
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
};
using OwnedObj = Owned<pdf_obj, pdf_drop_obj>;
using OwnedBuffer = Owned<fz_buffer, fz_drop_buffer>;
using OwnedMap = Owned<pdf_graft_map, pdf_drop_graft_map>;
inline void dropPdf(fz_context* ctx, pdf_document* doc) { if (doc) fz_drop_document(ctx, &doc->super); }

/** One copy on a new PDF, and what of its original it shows. Rectangles are in points from the page's top-left, y down. */
struct PlacedCopy {
    /** Page of the new PDF. */
    int page = 0;
    /** The cut size on the new page, and what the copy is cut off at. */
    const double* placedPt = nullptr;
    const double* clipPt = nullptr;
    /** The cut size on the original, and the area of it that the original engine shows. */
    const double* sourcePt = nullptr;
    const double* shownPt = nullptr;
    int sourcePage = 0;
    int rotation = 0;
    double scale = 1;
};

/**
 * Compares one copy with its original at 300 ppi, ink by ink. `original` shows only `shownPt` of its page, turned by
 * `rotation`. Returns the inks that differ, or nothing. `heightFactor` is that of a distorted new page.
 */
inline std::string differingInks(PdfSeparationEngine& made, PdfSeparationEngine& original, const PlacedCopy& p, double heightFactor,
                                 std::initializer_list<double> otherGrids, const CancellationToken& cancel,
                                 const std::string& sourceName, const std::string& copyName) {
    std::string error;
    // How far the area reaches beyond the label on each side of the placed copy: left, top, right, bottom.
    const double beyond[4] = {p.sourcePt[0] - p.shownPt[0], p.sourcePt[1] - p.shownPt[1], p.shownPt[2] - p.sourcePt[2],
                              p.shownPt[3] - p.sourcePt[3]};
    double around[4];
    for (int side = 0; side < 4; ++side) around[(side + p.rotation / 90) % 4] = beyond[side] * p.scale;
    const double left = p.placedPt[0] - around[0], top = p.placedPt[1] - around[1];
    const double widthPt = p.placedPt[2] + around[2] - left, heightPt = p.placedPt[3] + around[3] - top;

    double scale = std::max(kCheckPpi / 72, (kMinRasterPx + 6) / std::min(p.placedPt[2] - p.placedPt[0], p.placedPt[3] - p.placedPt[1]));
    // Half a pixel could be rounded one way here and the other way in extractRegion.
    const auto halfway = [&](double lengthPt) {
        const double pixels = lengthPt * scale;
        return std::abs(pixels - std::floor(pixels) - 0.5) < 0.05;
    };
    for (int i = 0; i < 2000 && (halfway(widthPt) || halfway(heightPt)); ++i) scale *= 1.0001;
    const int width = static_cast<int>(std::lround(widthPt * scale)), height = static_cast<int>(std::lround(heightPt * scale));
    const double sx = width / widthPt, sy = height / heightPt;

    const auto draw = [&](PdfSeparationEngine& engine, int index, double x, double y, double w, double h, double factor, double stretch,
                          int wPx, int hPx, PageSeparation* out) {
        stopIfCancelled(cancel);
        int contentErrors = 0;
        if (!engine.extractRegionKeepingPage(index, static_cast<float>(x), static_cast<float>(y * stretch), static_cast<float>(x + w),
                                             static_cast<float>((y + h) * stretch), static_cast<float>(factor), out, &error,
                                             RenderUsage::Print, &contentErrors, 1 / stretch))
            throw Failure(error);
        if (contentErrors > 0) throw Failure(sourceName + " is damaged and could not be drawn completely.");
        if (out->widthPx != wPx || out->heightPx != hPx) throw Failure(copyName + " could not be drawn at the requested resolution.");
    };
    /** On a pixel grid that starts `shift` pixels further. */
    const auto compare = [&](double shift) {
        // The part of the area that can print, in whole pixels.
        const int x0 = std::max(0, static_cast<int>(std::ceil((p.clipPt[0] - left) * sx - shift - 1e-3)));
        const int y0 = std::max(0, static_cast<int>(std::ceil((p.clipPt[1] - top) * sy - shift - 1e-3)));
        const int x1 = std::min(width - (shift > 0), static_cast<int>(std::floor((p.clipPt[2] - left) * sx - shift + 1e-3)));
        const int y1 = std::min(height - (shift > 0), static_cast<int>(std::floor((p.clipPt[3] - top) * sy - shift + 1e-3)));
        const int w = x1 - x0, h = y1 - y0;
        const int across = (w - 1) / (kTilePx - 2) + 1, down = (h - 1) / (kTilePx - 2) + 1;
        PlateComparer comparer(width, height, kAllowedLevels);
        PageSeparation found, expected;
        for (int row = 0; row < down; ++row)
            for (int column = 0; column < across; ++column) {
                const auto edge = [](int from, int length, int index, int count) {
                    return from + static_cast<int>(static_cast<long long>(length) * index / count);
                };
                PlateComparer::Rect core{edge(x0, w, column, across), edge(y0, h, row, down), edge(x0, w, column + 1, across),
                                         edge(y0, h, row + 1, down)};
                const int fromX = std::max(x0, core.x0 - 1), fromY = std::max(y0, core.y0 - 1);  // the pixel rule looks one pixel further
                const int wPx = std::min(x1, core.x1 + 1) - fromX, hPx = std::min(y1, core.y1 + 1) - fromY;
                core = {std::max(core.x0, x0 + kEdgePx), std::max(core.y0, y0 + kEdgePx), std::min(core.x1, x1 - kEdgePx),
                        std::min(core.y1, y1 - kEdgePx)};
                const double x = (fromX + shift) / sx, y = (fromY + shift) / sy;
                draw(original, p.sourcePage, x / p.scale, y / p.scale, wPx / sx / p.scale, hPx / sy / p.scale, scale * p.scale, 1, wPx,
                     hPx, &expected);
                draw(made, p.page, left + x, top + y, wPx / sx, hPx / sy, scale, heightFactor, wPx, hPx, &found);
                if (!comparer.addTile(found, expected, fromX, fromY, core, &error)) throw Failure(error);
            }
        PageCompareResult result;
        comparer.finish(static_cast<float>(width / sx), static_cast<float>(height / sy), &result);
        return result;
    };
    const auto a = compare(0);
    if (a.state == PageCompareResult::State::NoDifferenceFound) return {};
    // Small letters and thin lines are rounded to parts of a pixel, in one PDF sometimes to the other side. Such specks are
    // somewhere else on every grid. A real difference is at the same place on all of them (STEP_REPEAT_SPEC.md 5.6.4).
    bool real = !a.addedInks.empty() || !a.removedInks.empty() || a.moreAreas;
    if (!real) {
        const double close = 3 / scale;
        auto remaining = a.areas;
        for (const double shift : otherGrids) {
            const auto b = compare(shift);
            if (!b.moreAreas)
                remaining.erase(std::remove_if(remaining.begin(), remaining.end(), [&](const auto& one) {
                    return std::none_of(b.areas.begin(), b.areas.end(), [&](const auto& other) {
                        return one.x0Pt < other.x1Pt + close && other.x0Pt < one.x1Pt + close && one.y0Pt < other.y1Pt + close &&
                               other.y0Pt < one.y1Pt + close;
                    });
                }), remaining.end());
            if (remaining.empty()) break;
        }
        real = !remaining.empty();
    }
    if (!real) return {};
    std::string list;
    const auto add = [&](const std::string& ink) { list += (list.empty() ? "" : ", ") + ink; };
    for (const auto& ink : a.addedInks) add(ink);
    for (const auto& ink : a.removedInks) add(ink);
    for (const auto& ink : a.changedInks) add(ink.ink);
    return list.empty() ? std::string("unknown ink") : list;
}

/** Does something print on a page of the new PDF outside all `allowed` rectangles? Looked at with 150 ppi. */
inline bool printsElsewhere(PdfSeparationEngine& made, int index, double widthPt, double heightPt,
                            const std::vector<const double*>& allowed, double heightFactor, const CancellationToken& cancel) {
    constexpr double kScale = 150.0 / 72, kStep = 1500 / kScale, kInset = kEdgePx / kScale;
    const auto pieces = [](double length) { return std::max(1, static_cast<int>(std::ceil(length / kStep))); };
    const int across = pieces(widthPt), down = pieces(heightPt);
    const double w = widthPt / across, h = heightPt / down, f = heightFactor;
    PageSeparation found;
    std::string error;
    std::vector<bool> planned;
    for (int row = 0; row < down; ++row)
        for (int column = 0; column < across; ++column) {
            stopIfCancelled(cancel);
            const double x0 = column * w, y0 = row * h;
            int contentErrors = 0;
            if (!made.extractRegionKeepingPage(index, static_cast<float>(x0), static_cast<float>(y0 * f), static_cast<float>(x0 + w),
                                               static_cast<float>((y0 + h) * f), static_cast<float>(kScale), &found, &error,
                                               RenderUsage::Print, &contentErrors, 1 / f))
                throw Failure(error);
            const double sx = found.widthPx / w, sy = found.heightPx / h;
            planned.assign(static_cast<size_t>(found.widthPx) * found.heightPx, false);
            for (const double* rect : allowed) {
                const int left = std::max(0, static_cast<int>(std::floor((rect[0] - kInset - x0) * sx)));
                const int right = std::min(found.widthPx, static_cast<int>(std::ceil((rect[2] + kInset - x0) * sx)));
                const int top = std::max(0, static_cast<int>(std::floor((rect[1] - kInset - y0) * sy)));
                const int bottom = std::min(found.heightPx, static_cast<int>(std::ceil((rect[3] + kInset - y0) * sy)));
                for (int y = top; y < bottom; ++y)
                    for (int x = left; x < right; ++x) planned[static_cast<size_t>(y) * found.widthPx + x] = true;
            }
            for (const auto& plane : found.planes)
                for (size_t i = 0; i < plane.pixels.size(); ++i)
                    if (plane.pixels[i] > kAllowedLevels && !planned[i]) return true;
        }
    return false;
}

/** Marks a page as a step and repeat layout, and records its distortion: PieceInfo, ISO 32000-2, 14.5. */
inline void recordStepRepeatMark(fz_context* ctx, pdf_obj* page, double factor) {
    char now[32] = {};
    const std::time_t seconds = std::time(nullptr);
    if (const std::tm* utc = std::gmtime(&seconds)) std::strftime(now, sizeof(now), "D:%Y%m%d%H%M%SZ", utc);
    pdf_dict_puts_drop(ctx, page, "LastModified", pdf_new_text_string(ctx, now));
    pdf_obj* pieces = pdf_dict_get(ctx, page, PDF_NAME(PieceInfo));
    if (!pdf_is_dict(ctx, pieces)) pieces = pdf_dict_put_dict(ctx, page, PDF_NAME(PieceInfo), 1);
    pdf_obj* own = pdf_dict_gets(ctx, pieces, "LibreXpress");
    if (!pdf_is_dict(ctx, own)) own = pdf_dict_puts_dict(ctx, pieces, "LibreXpress", 2);
    pdf_dict_puts_drop(ctx, own, "LastModified", pdf_new_text_string(ctx, now));
    pdf_obj* priv = pdf_dict_get(ctx, own, PDF_NAME(Private));
    if (!pdf_is_dict(ctx, priv)) priv = pdf_dict_put_dict(ctx, own, PDF_NAME(Private), 2);
    pdf_dict_puts_drop(ctx, priv, "StepRepeat", PDF_TRUE);
    if (factor < 1) pdf_dict_puts_drop(ctx, priv, "HeightFactor", pdf_new_real(ctx, static_cast<float>(factor)));
}

inline bool docHasOcProperties(fz_context* ctx, pdf_document* doc) {
    bool yes = false;
    guarded(ctx, [&] {
        pdf_obj* root = pdf_dict_get(ctx, pdf_trailer(ctx, doc), PDF_NAME(Root));
        yes = pdf_dict_get(ctx, root, PDF_NAME(OCProperties)) != nullptr;
    });
    return yes;
}

inline std::string heightChange(double factor) {
    std::string out = "q\n1 0 0 ";
    appendPdfNumber(&out, factor);
    return out + "0 0 cm\n";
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

}  // namespace pdffix::layoutpdf
