// Writes a gang label layout as a new PDF and checks it (docs/prepress/GANG_LAYOUT_SPEC.md 7 and 8).
// The layout itself is planned in GangLayout.cpp.

#include "GangLayout.h"

#include "ColorReplace.h"
#include "PageGeometry.h"

#include <algorithm>
#include <locale>
#include <memory>
#include <sstream>

#if PDFFIX_HAVE_MUPDF
#include "LayoutPdf.h"
#endif

namespace pdffix {

#if !PDFFIX_HAVE_MUPDF

bool writeGangLayout(const std::string&, const std::string&, const GangOptions&, const pexport::FileStat*,
                     const CancellationToken&, const std::function<void(double)>&, PdfPublishResult* result,
                     std::string* error, const std::shared_ptr<pexport::IFileOps>&) {
    if (result) *result = {};
    if (error) *error = "Gang labels requires MuPDF.";
    return false;
}

bool checkGangLayout(const std::string&, const std::string&, const GangOptions&, const CancellationToken&,
                     const std::function<void(double)>&, std::string* error) {
    if (error) *error = "Gang labels requires MuPDF.";
    return false;
}

#else

namespace {

using namespace layoutpdf;

constexpr double kInsidePagePt = 0.05;

std::string labelName(size_t index) { return "Label " + std::to_string(index + 1); }
std::string formName(size_t index) { return "L" + std::to_string(index + 1); }

std::string labelPath(const std::string& input, const GangOptions& o, size_t index) {
    const auto& path = o.labels[index].source.path;
    return path.empty() ? input : path;
}

/** The labels as step and repeat takes them, to look for their inks. */
StepRepeatOptions asStepRepeat(const GangOptions& o) {
    StepRepeatOptions out;
    for (const auto& label : o.labels) out.labels.push_back(label.source);
    out.bleedPt = o.bleedPt;
    return out;
}

/** Everything that is drawn beside the labels, and the inks it prints in. */
struct Marks {
    std::vector<LayoutInk> inks;
    std::vector<LayoutMark> marks;
};

/** Marks of the settings print in the chosen inks, crop marks in all inks of the layout. */
Marks marksOf(const std::string& input, const GangOptions& o, const GangPlan& plan, const CancellationToken& cancel) {
    Marks out;
    if (plan.marks.empty() && plan.cutMarks.empty()) return out;
    LayoutInksReport report;
    std::string error;
    if (!findMultiLabelInks(input, asStepRepeat(o), cancel, &report, &error)) throw Failure(error);
    for (const auto& info : report.inks) out.inks.push_back(info.ink);
    out.marks = plan.marks;
    for (auto& mark : out.marks)
        for (int& at : mark.inks) {
            const auto& ink = o.marks.inks[static_cast<size_t>(at)];
            const auto found = std::find(out.inks.begin(), out.inks.end(), ink);
            if (found == out.inks.end()) throw Failure("The marks use " + layoutInkTitle(ink) + ", which does not print in any label.");
            at = static_cast<int>(found - out.inks.begin());
        }
    if (out.inks.empty()) return out;  // nothing prints, so no plate needs marks
    for (auto mark : plan.cutMarks) {
        mark.inks.clear();
        for (size_t i = 0; i < out.inks.size(); ++i) mark.inks.push_back(static_cast<int>(i));
        out.marks.push_back(std::move(mark));
    }
    return out;
}

/** The sources of all labels, in one MuPDF context. */
struct Sources {
    fz_context* ctx = nullptr;
    std::vector<std::unique_ptr<OpenPdf>> labels;

    Sources(const std::string& input, const GangOptions& o) : ctx(newMupdfContext(FZ_STORE_DEFAULT)) {
        if (!ctx) throw Failure("Could not create a MuPDF context.");
        try {
            for (size_t i = 0; i < o.labels.size(); ++i)
                labels.push_back(std::make_unique<OpenPdf>(labelPath(input, o, i), o.labels[i].source.pageIndex, ctx));
        } catch (...) {
            close();
            throw;
        }
    }
    ~Sources() { close(); }
    Sources(const Sources&) = delete;
    Sources& operator=(const Sources&) = delete;

private:
    void close() {
        labels.clear();  // before their context
        fz_drop_context(ctx);
    }
};

/** Refuses what cannot be placed (specification 7). */
void refuseLabels(const std::string& input, const std::string& output, const GangOptions& o, Sources& sources) {
    const auto ops = pexport::makeWinFileOps();
    for (size_t i = 0; i < o.labels.size(); ++i) {
        const std::string path = labelPath(input, o, i), name = labelName(i);
        const StepRepeatLabel& label = o.labels[i].source;
        OpenPdf& pdf = *sources.labels[i];
        if (sameFilePath(path, output)) throw Failure("The output file cannot be the same as the file of " + name + ".");
        if (label.expectedStat && !replacementSourceMatches(*ops, path, *label.expectedStat))
            throw Failure(name + ": the file changed on disk. Add it again first.");
        if (!sameFilePath(path, labelPath(input, o, 0)) && docHasOcProperties(pdf.ctx, pdf.doc))
            throw Failure(name + " has layers. In this version only the first file may have layers.");
        const double* r = label.labelPt;
        if (r[0] < -kInsidePagePt || r[1] < -kInsidePagePt || r[2] > pdf.widthPt + kInsidePagePt || r[3] > pdf.heightPt + kInsidePagePt)
            throw Failure(name + ": the label area is not completely on its page.");
        PdfSeparationEngine engine;
        std::string problem;
        std::vector<std::string> warnings;
        if (!engine.loadDocument(path, &problem)) throw Failure(problem);
        if (!engine.detectUnsupportedVisibility(label.pageIndex, &warnings, &problem))
            throw Failure(problem.empty() ? "The layers could not be checked." : problem);
        if (!warnings.empty()) throw Failure(warnings.front());
        double area[4];
        grow(r, o.bleedPt, area);
        const auto [annotation, pattern, damaged] = findObstacles(pdf, area);
        if (damaged) throw Failure(name + " is damaged and could not be drawn completely.");
        if (annotation)
            throw Failure(name + " has an annotation or form field that prints. It is not part of the artwork and would be lost.");
        if (pattern) throw Failure(name + " contains a repeating pattern. Gang labels cannot check patterns yet.");
        if (recordedFactor(pdf.ctx, pdf.page->obj) < 1) throw Failure(name + " is already distorted for a flexo plate.");
        if (!blendsInCmyk(pdf.ctx, pdf.page->obj))
            throw Failure(name + " blends its colours in a colour space other than CMYK and cannot be mixed in this layout.");
    }
}

std::string drawingOf(const GangOptions& o, const GangPlan& plan, const Sources& sources) {
    std::string out;
    for (const auto& copy : plan.copies) {
        const size_t i = static_cast<size_t>(copy.labelIndex);
        const Matrix m = placeMatrix(sources.labels[i]->toView, o.labels[i].source.labelPt, copy.labelPt, copy.rotation, 1,
                                     plan.pageHeightPt);
        out += "q\n";
        for (const double v : {copy.clipPt[0], plan.pageHeightPt - copy.clipPt[3], copy.clipPt[2] - copy.clipPt[0],
                               copy.clipPt[3] - copy.clipPt[1]})
            appendPdfNumber(&out, v);
        out += "re W n\n";
        for (const double v : {m.a, m.b, m.c, m.d, m.e, m.f}) appendPdfNumber(&out, v);
        out += "cm\n/" + formName(i) + " Do\nQ\n";
    }
    return out;
}

void buildGang(const std::string& input, const std::string& output, const std::string& staged, const GangOptions& o,
               const GangPlan& plan, const Marks& marks, const CancellationToken& cancel) {
    Sources sources(input, o);
    fz_context* ctx = sources.ctx;
    refuseLabels(input, output, o, sources);

    std::string drawing;
    if (o.heightFactor < 1) drawing += heightChange(o.heightFactor);
    drawing += drawingOf(o, plan, sources);
    drawing += layoutMarksDrawing(marks.marks, marks.inks, plan.pageHeightPt);
    if (o.heightFactor < 1) drawing += "Q\n";

    Owned<pdf_document, dropPdf> made(ctx);
    OwnedObj own(ctx), page(ctx), group(ctx);
    OwnedBuffer content(ctx);
    pdf_obj* xobjects = nullptr;
    guarded(ctx, [&] {
        made.value = pdf_create_document(ctx);
        own.value = pdf_new_dict(ctx, made.value, 3);
        xobjects = pdf_dict_put_dict(ctx, own.value, PDF_NAME(XObject), static_cast<int>(o.labels.size()));
    });
    // One graft map for each open PDF. Each is prepared before its map is used, because that can add objects.
    std::vector<std::unique_ptr<OwnedMap>> maps;
    std::vector<std::unique_ptr<OwnedObj>> resources;
    for (size_t i = 0; i < o.labels.size(); ++i) {
        stopIfCancelled(cancel);
        OpenPdf& source = *sources.labels[i];
        try {
            ResourceWalk(source).run();
        } catch (const Failure& failure) {
            throw Failure(labelName(i) + ": " + failure.what());
        }
        maps.push_back(std::make_unique<OwnedMap>(ctx));
        resources.push_back(std::make_unique<OwnedObj>(ctx));
        OwnedMap& map = *maps.back();
        OwnedObj& grafted = *resources.back();
        OwnedObj form(ctx);
        OwnedBuffer artwork(ctx), part(ctx);
        double area[4];
        grow(o.labels[i].source.labelPt, o.bleedPt, area);
        const Matrix back = source.toView.inverse();
        const auto p = back.apply(area[0], area[1]), q = back.apply(area[2], area[3]);
        guarded(ctx, [&] {
            pdf_obj* object = source.page->obj;
            map.value = pdf_new_graft_map(ctx, made.value);
            artwork.value = fz_new_buffer(ctx, 4096);
            pdf_obj* contents = pdf_dict_get(ctx, object, PDF_NAME(Contents));
            const bool several = pdf_is_array(ctx, contents) != 0;
            for (int k = 0, n = several ? pdf_array_len(ctx, contents) : 1; contents && k < n; ++k) {
                part.value = pdf_load_stream(ctx, several ? pdf_array_get(ctx, contents, k) : contents);
                fz_append_buffer(ctx, artwork.value, part.value);
                fz_append_byte(ctx, artwork.value, '\n');  // an operator never continues in the next stream
                fz_drop_buffer(ctx, part.value);
                part.value = nullptr;
            }
            if (pdf_obj* from = pdf_dict_get_inheritable(ctx, object, PDF_NAME(Resources)))
                grafted.value = pdf_graft_mapped_object(ctx, map.value, from);
            // Artwork outside the MediaBox was never on the page.
            const fz_rect media = pdf_to_rect(ctx, pdf_dict_get_inheritable(ctx, object, PDF_NAME(MediaBox)));
            fz_rect box = fz_make_rect(static_cast<float>(std::min(p.first, q.first)), static_cast<float>(std::min(p.second, q.second)),
                                       static_cast<float>(std::max(p.first, q.first)), static_cast<float>(std::max(p.second, q.second)));
            box = fz_intersect_rect(box, media);
            form.value = pdf_new_xobject(ctx, made.value, box, fz_identity, grafted.value, artwork.value);
            pdf_dict_puts(ctx, xobjects, formName(i).c_str(), form.value);
            // The group belongs to the page and not to the forms: overprint and blending then work as on the original.
            if (!group.value)
                if (pdf_obj* from = pdf_dict_get(ctx, object, PDF_NAME(Group)))
                    group.value = pdf_graft_mapped_object(ctx, map.value, from);
        });
    }

    std::vector<pdf_obj*> artwork;
    for (const auto& one : resources) artwork.push_back(one->value);
    std::set<int> visited;
    OpenPdf& first = *sources.labels.front();
    guarded(ctx, [&] {
        if (!marks.marks.empty()) addMarkResources(ctx, made.value, own.value, artwork, marks.inks, &visited);
        // Layers and the output intent come from the first file.
        pdf_obj* fromRoot = pdf_dict_get(ctx, pdf_trailer(ctx, first.doc), PDF_NAME(Root));
        pdf_obj* toRoot = pdf_dict_get(ctx, pdf_trailer(ctx, made.value), PDF_NAME(Root));
        pdf_obj* const kept[] = {PDF_NAME(OCProperties), PDF_NAME(OutputIntents)};
        for (pdf_obj* key : kept)
            if (pdf_obj* value = pdf_dict_get(ctx, fromRoot, key))
                pdf_dict_put_drop(ctx, toRoot, key, pdf_graft_mapped_object(ctx, maps.front()->value, value));

        content.value = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char*>(drawing.data()), drawing.size());
        const fz_rect sheet = fz_make_rect(0, 0, static_cast<float>(plan.pageWidthPt),
                                           static_cast<float>(plan.pageHeightPt * o.heightFactor));
        page.value = pdf_add_page(ctx, made.value, sheet, 0, own.value, content.value);
        pdf_dict_put_rect(ctx, page.value, PDF_NAME(TrimBox), sheet);
        if (group.value) pdf_dict_put(ctx, page.value, PDF_NAME(Group), group.value);
        // The mark of step and repeat: trapping and white plate refuse such a page.
        recordStepRepeatMark(ctx, page.value, o.heightFactor);
        pdf_insert_page(ctx, made.value, -1, page.value);
        pdf_write_options options = pdf_default_write_options;
        options.do_garbage = 3;
        options.do_compress = 1;
        pdf_save_document(ctx, made.value, staged.c_str(), &options);
    });
}

// ---- checking (specification 8) ---------------------------------------------------------------------------

std::string where(const GangPlan& plan, size_t copy) {
    return "label " + std::to_string(plan.copies[copy].labelIndex + 1) + " (copy " + std::to_string(copy + 1) + " of " +
           std::to_string(plan.copies.size()) + ")";
}

/** The page draws each label's form at the planned places, the marks, and nothing else. */
void checkStructure(const std::string& input, const std::string& layout, const GangOptions& o, const GangPlan& plan,
                    const Marks& marks) {
    Sources sources(input, o);
    const OpenPdf made(layout, 0);
    fz_context* ctx = made.ctx;
    const bool marked = !marks.marks.empty();
    const auto spots = std::count_if(marks.inks.begin(), marks.inks.end(), [](const LayoutInk& ink) { return ink.kind == kInkSpot; });
    bool sound = false;
    OwnedBuffer data(ctx);
    unsigned char* bytes = nullptr;
    size_t length = 0;
    guarded(ctx, [&] {
        pdf_obj* page = made.page->obj;
        pdf_obj* resources = pdf_dict_get(ctx, page, PDF_NAME(Resources));
        pdf_obj* objects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
        sound = pdf_count_pages(ctx, made.doc) == 1 && pdf_dict_len(ctx, resources) == (marked ? (spots ? 3 : 2) : 1) &&
                pdf_dict_len(ctx, objects) == static_cast<int>(o.labels.size()) &&
                pdf_dict_get_inheritable_int(ctx, page, PDF_NAME(Rotate)) == 0 && !pdf_dict_get(ctx, page, PDF_NAME(UserUnit)) &&
                !pdf_dict_get(ctx, page, PDF_NAME(Annots)) &&
                pdf_dict_getp(ctx, page, "PieceInfo/LibreXpress/Private/StepRepeat") != nullptr;
        for (size_t i = 0; i < o.labels.size() && sound; ++i)
            sound = pdf_name_eq(ctx, pdf_dict_get(ctx, pdf_dict_gets(ctx, objects, formName(i).c_str()), PDF_NAME(Subtype)),
                                PDF_NAME(Form)) != 0;
        if (marked) {
            pdf_obj* state = pdf_dict_getp(ctx, resources, "ExtGState/MarkOverprint");
            sound = sound && pdf_dict_get_bool(ctx, state, PDF_NAME(OP)) && pdf_dict_get_bool(ctx, state, PDF_NAME(op)) &&
                    pdf_dict_get_int(ctx, state, PDF_NAME(OPM)) == 1;
        }
        data.value = pdf_load_stream(ctx, pdf_dict_get(ctx, page, PDF_NAME(Contents)));
        length = fz_buffer_storage(ctx, data.value, &bytes);
    });
    if (!sound || std::abs(made.widthPt - plan.pageWidthPt) > 0.01 ||
        std::abs(made.heightPt - plan.pageHeightPt * o.heightFactor) > 0.01 ||
        std::abs(recordedFactor(ctx, made.page->obj) - o.heightFactor) > 1e-6)
        throw Failure("The new page is not built as planned.");

    std::string drawing(reinterpret_cast<const char*>(bytes), length);
    const std::string before = o.heightFactor < 1 ? heightChange(o.heightFactor) : std::string();
    const std::string after = layoutMarksDrawing(marks.marks, marks.inks, plan.pageHeightPt) + (before.empty() ? "" : "Q\n");
    while (!drawing.empty() && drawing.back() != '\n') drawing.pop_back();
    if (drawing.compare(0, before.size(), before) != 0) throw Failure("The new page does not have the planned height.");
    if (drawing.size() < before.size() + after.size() ||
        drawing.compare(drawing.size() - after.size(), after.size(), after) != 0)
        throw Failure("The marks are not drawn as planned.");
    drawing = drawing.substr(before.size(), drawing.size() - before.size() - after.size());

    std::istringstream in(drawing);
    in.imbue(std::locale::classic());
    const auto word = [&](const std::string& expected) {
        std::string found;
        in >> found;
        return found == expected;
    };
    const auto near = [](double a, double b) { return std::abs(a - b) < 0.01; };
    for (size_t n = 0; n < plan.copies.size(); ++n) {
        const auto& copy = plan.copies[n];
        const size_t i = static_cast<size_t>(copy.labelIndex);
        double clip[4] = {}, m[6] = {};
        bool ok = word("q");
        for (double& v : clip) in >> v;
        ok = ok && word("re") && word("W") && word("n");
        for (double& v : m) in >> v;
        ok = ok && word("cm") && word("/" + formName(i)) && word("Do") && word("Q") && in.good();
        ok = ok && near(clip[0], copy.clipPt[0]) && near(plan.pageHeightPt - clip[1], copy.clipPt[3]) &&
             near(clip[0] + clip[2], copy.clipPt[2]) && near(plan.pageHeightPt - clip[1] - clip[3], copy.clipPt[1]);
        // Three corners of the original label fix the place, size, direction and handedness of the copy.
        const Matrix back = sources.labels[i]->toView.inverse();
        for (int corner = 0; corner < 3 && ok; ++corner) {
            const auto view = cornerOf(o.labels[i].source.labelPt, corner);
            const auto own = back.apply(view.first, view.second);
            const auto placed = Matrix{m[0], m[1], m[2], m[3], m[4], m[5]}.apply(own.first, own.second);
            const auto expected = cornerOf(copy.labelPt, corner + copy.rotation / 90);
            ok = near(placed.first, expected.first) && near(plan.pageHeightPt - placed.second, expected.second);
        }
        if (!ok) throw Failure("The " + where(plan, n) + " is missing, swapped, or in the wrong place.");
    }
    std::string rest;
    if (in >> rest) throw Failure("The new page contains more than the planned labels.");
}

/** A label as it looks on its own page, turned as some copies are. */
struct Original {
    PdfSeparationEngine engine;
    double shown[4] = {0, 0, 0, 0};
};

std::unique_ptr<Original> openOriginal(const std::string& input, const GangOptions& o, size_t label, int rotation) {
    auto out = std::make_unique<Original>();
    const int page = o.labels[label].source.pageIndex;
    std::string error;
    if (!out->engine.loadDocument(labelPath(input, o, label), &error)) throw Failure(error);
    PageGeometry geometry;
    if (!out->engine.pageGeometry(page, &geometry, &error) || !geometry.available) throw Failure("The page size could not be read.");
    grow(o.labels[label].source.labelPt, o.bleedPt, out->shown);
    for (int i = 0; i < 2; ++i) {
        out->shown[i] = std::max<double>(out->shown[i], geometry.media[i]);
        out->shown[i + 2] = std::min<double>(out->shown[i + 2], geometry.media[i + 2]);
    }
    const float shown[4] = {static_cast<float>(out->shown[0]), static_cast<float>(out->shown[1]), static_cast<float>(out->shown[2]),
                            static_cast<float>(out->shown[3])};
    if (!out->engine.showOnlyArea(page, shown, rotation, &error)) throw Failure(error);
    return out;
}

void checkGang(const std::string& input, const std::string& layout, const GangOptions& o, const GangPlan& plan, const Marks& marks,
               const CancellationToken& cancel, const std::function<void(double)>& progress) {
    checkStructure(input, layout, o, plan, marks);
    const size_t workers = workersFor(plan.copies.size());
    std::vector<std::unique_ptr<PdfSeparationEngine>> made;  // one per thread
    std::vector<std::map<std::pair<int, int>, std::unique_ptr<Original>>> originals(workers);
    std::string error;
    for (size_t i = 0; i < workers; ++i) {
        made.push_back(std::make_unique<PdfSeparationEngine>());
        if (!made.back()->loadDocument(layout, &error)) throw Failure("The new PDF cannot be opened: " + error);
    }
    inParallel(plan.copies.size(), workers, [&](size_t worker, size_t n) {
        const auto& copy = plan.copies[n];
        const size_t label = static_cast<size_t>(copy.labelIndex);
        auto& original = originals[worker][{copy.labelIndex, copy.rotation}];
        if (!original) original = openOriginal(input, o, label, copy.rotation);
        const PlacedCopy placed{0, copy.labelPt, copy.clipPt, o.labels[label].source.labelPt, original->shown,
                                o.labels[label].source.pageIndex, copy.rotation, 1};
        const std::string difference = differingInks(*made[worker], original->engine, placed, o.heightFactor,
                                                     {0.4, 0.7, 0.2, 0.55, 0.85, 0.1}, cancel, labelName(label), where(plan, n));
        if (!difference.empty()) throw Failure("The " + where(plan, n) + " would not print like the original (" + difference + ").");
    }, [&](double done) { if (progress) progress(0.9 * done); });

    checkLayoutMarks(*made.front(), 0, marks.marks, marks.inks, o.heightFactor, cancel);
    std::vector<const double*> allowed;
    for (const auto& copy : plan.copies) allowed.push_back(copy.clipPt);
    for (const auto& mark : marks.marks) allowed.push_back(mark.rectPt);
    if (printsElsewhere(*made.front(), 0, plan.pageWidthPt, plan.pageHeightPt, allowed, o.heightFactor, cancel))
        throw Failure("Artwork would print between the labels.");
    if (progress) progress(1);
}

}  // namespace

bool checkGangLayout(const std::string& input, const std::string& layout, const GangOptions& options, const CancellationToken& cancel,
                     const std::function<void(double)>& progress, std::string* error) {
    GangPlan plan;
    if (!planGangLayout(options, cancel, &plan, error)) return false;
    return attempt(error, [&] {
        checkGang(input, layout, options, plan, marksOf(input, options, plan, cancel), cancel, progress);
    });
}

bool writeGangLayout(const std::string& input, const std::string& output, const GangOptions& options,
                     const pexport::FileStat* expectedSource, const CancellationToken& cancel,
                     const std::function<void(double)>& progress, PdfPublishResult* result, std::string* error,
                     const std::shared_ptr<pexport::IFileOps>& fileOps) {
    if (result) *result = {};
    GangPlan plan;
    std::string message;
    if (!planGangLayout(options, cancel, &plan, &message)) {
        if (result) {
            result->status = PdfPublishStatus::InvalidInput;
            result->error = message;
        }
        if (error) *error = message;
        return false;
    }
    Marks marks;
    return publishVerifiedPdf(
        input, output, "gang-labels", expectedSource, cancel, fileOps,
        [&](const std::string& staged, std::string* reason) {
            return attempt(reason, [&] {
                marks = marksOf(input, options, plan, cancel);
                buildGang(input, output, staged, options, plan, marks, cancel);
            });
        },
        [&](const std::string& staged, std::string* reason) {
            return attempt(reason, [&] { checkGang(input, staged, options, plan, marks, cancel, progress); });
        },
        result, error);
}

#endif

}  // namespace pdffix
