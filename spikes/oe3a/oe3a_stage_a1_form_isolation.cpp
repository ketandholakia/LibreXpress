// Stage A1 only. The preflight and diagnostics never reach the editor.
#include "spot_tint_probe_support.h"
#include "export_tiff_test_support.h"
#include "ObjectModel.h"
#include "ColourReplacementEditorModel.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <windows.h>

#include <mupdf/pdf.h>

namespace oe3a {
namespace {
using namespace pdffix;
namespace fs = std::filesystem;

#define CHECK(condition) do { \
    if (!(condition)) { std::fprintf(stderr, "A1 FAIL line %d: %s\n", __LINE__, #condition); std::exit(1); } \
} while (0)

enum class Layout { Direct, Explicit, Inherited, SharedSpace, SameName, Repeated,
                    SharedPages, Nested, SavedState, Unrelated };
enum class Tint { Source, Edited, Isolated };
constexpr int pageSize = 128;
constexpr char target[] = "A1 Target";
constexpr char other[] = "A1 Other";
constexpr char state[] = "/State << /OP true /op true /OPM 1 /ca 1 /CA 1 /BM /Multiply >>";
constexpr char fill[] = "0 0 12 12 re f";

bool hasForm(Layout layout) {
    return layout != Layout::Direct && layout != Layout::Unrelated;
}

bool leaks(Layout layout) {
    return layout == Layout::Inherited || layout == Layout::Repeated ||
           layout == Layout::SharedPages || layout == Layout::Nested;
}

std::string ref(int number) {
    return std::to_string(number) + " 0 R";
}

std::string authored(Layout layout, Tint tint) {
    tt::MiniPdf pdf;
    // A two-sample CMYK function (magenta) so comparison covers function stream
    // identity as well as the composite effect of the alternate.
    const auto fn = ref(pdf.stream("/FunctionType 0 /Domain [0 1] /Range [0 1 0 1 0 1 0 1] "
                                   "/Size [2] /BitsPerSample 8",
                                   std::string("\0\0\0\0\0\xff\0\0", 8)));
    const auto separation = spotDef(target, fn);
    const auto shared = ref(pdf.add(separation));
    const std::string spot = "/ColorSpace << /S " + shared +
        (layout == Layout::Unrelated ? " /U " + tt::sepCs(other, "0 0 0 1") : "") + " >> ";
    std::string formRef;
    if (hasForm(layout)) {
        std::string formResources;
        std::string formPaint = fill;
        if (layout == Layout::Explicit || layout == Layout::SharedSpace || layout == Layout::SameName) {
            const std::string internal = layout == Layout::SharedSpace ? shared :
                layout == Layout::SameName ? tt::sepCs(target, "0 .2 .8 0") : separation;
            formResources = "/ColorSpace << /Inside " + internal + " >>";
            formPaint = std::string("/Inside cs 1 scn ") + fill;
        }
        const std::string header = "/Type /XObject /Subtype /Form /BBox [0 0 12 12] /Resources << ";
        formRef = ref(pdf.stream(header + formResources + " >>", formPaint));
        if (layout == Layout::Nested)
            formRef = ref(pdf.stream(header + "/XObject << /Inner " + formRef + " >> >>", "/Inner Do"));
    }
    const std::string resources = spot + "/ExtGState << " + state + " >>";
    const std::string box = "/MediaBox [0 0 128 128]";
    const std::string replacement = tint == Tint::Source ? "1" : ".65";
    const std::string direct = "/S cs " + replacement + " scn 8 8 12 12 re f /S CS " +
        replacement + " SCN 4 w 8 28 m 20 28 l S ";
    if (layout == Layout::SharedPages) pdf.page("q /State gs " + direct + "Q", resources, box);
    std::string content = "q /State gs ";
    if (layout == Layout::SavedState) content += "/S cs .4 scn q " + direct + "Q ";
    else content += direct;
    if (hasForm(layout)) {
        content += "q ";
        // Independently authored desired result: the same invocation sees the
        // original paint. This reset belongs only to the reference PDF.
        if (tint == Tint::Isolated && leaks(layout)) content += "/S cs 1 scn ";
        content += "1 0 0 1 40 8 cm /F Do Q ";
        if (layout == Layout::Repeated)
            content += "q /S cs .4 scn 1 0 0 1 70 8 cm /F Do Q ";
    }
    content += "Q ";
    if (layout == Layout::Unrelated)
        content += "q /U cs .4 scn 40 48 12 12 re f Q q .5 0 0 0 k 8 48 12 12 re f Q";
    const auto pageResources = resources + (hasForm(layout) ? " /XObject << /F " + formRef + " >>" : "");
    pdf.page(content, pageResources, box);
    if (layout == Layout::SharedPages || layout == Layout::Unrelated) pdf.page(content, pageResources, box);
    return pdf.build();
}

void writePdf(const std::string& path, const std::string& bytes) {
    std::ofstream file(fs::u8path(path), std::ios::binary);
    file << bytes;
    CHECK(file.good());
}

struct EligibilityProcessor {
    pdf_processor super;
    bool inlineImage;
};

void recordInline(fz_context*, pdf_processor* proc, fz_image*, const char*) {
    reinterpret_cast<EligibilityProcessor*>(proc)->inlineImage = true;
}

void countError(void* opaque, const char*) {
    ++*static_cast<int*>(opaque);
}

// Conservative document preflight for the initial vector-only boundary.
// Resolve effective page resources (including inherited page-tree resources)
// and use the existing MuPDF lexer for inline image detection. No rewriting.
bool eligible(const std::string& path, const Rule& rule, std::string& reason) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    CHECK(ctx);
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    EligibilityProcessor* proc = nullptr;
    int errors = 0;
    int pageNumber = 0;
    bool allowed = false;
    fz_set_error_callback(ctx, countError, &errors);
    fz_var(doc);
    fz_var(page);
    fz_var(proc);
    fz_var(pageNumber);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path.c_str());
        if (pdf_was_repaired(ctx, doc)) fz_throw(ctx, FZ_ERROR_FORMAT, "PDF needed repair");
        bool seen = false;
        const int count = pdf_count_pages(ctx, doc);
        for (int i = 0; i < count; ++i) {
            pageNumber = i + 1;
            page = pdf_load_page(ctx, doc, i);
            pdf_obj* resources = pdf_page_resources(ctx, page);
            pdf_obj* xobjects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
            for (int j = 0; j < pdf_dict_len(ctx, xobjects); ++j) {
                auto* object = pdf_dict_get_val(ctx, xobjects, j);
                if (pdf_name_eq(ctx, pdf_dict_get(ctx, object, PDF_NAME(Subtype)), PDF_NAME(Form)))
                    fz_throw(ctx, FZ_ERROR_ARGUMENT, "Form XObject /%s may use inherited page paint",
                             pdf_to_name(ctx, pdf_dict_get_key(ctx, xobjects, j)));
            }
            for (int j = 0; j < pdf_dict_len(ctx, resources); ++j) {
                auto* key = pdf_dict_get_key(ctx, resources, j);
                if (!pdf_name_eq(ctx, key, PDF_NAME(ColorSpace)) &&
                    !pdf_name_eq(ctx, key, PDF_NAME(ExtGState)) &&
                    !pdf_name_eq(ctx, key, PDF_NAME(ProcSet)))
                    fz_throw(ctx, FZ_ERROR_ARGUMENT, "unsupported /%s resource in vector-only profile",
                             pdf_to_name(ctx, key));
            }
            auto* pageObj = pdf_lookup_page_obj(ctx, doc, i);
            if (pdf_array_len(ctx, pdf_dict_get(ctx, pageObj, PDF_NAME(Annots))) ||
                pdf_dict_get(ctx, pageObj, PDF_NAME(Group)))
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "annotations or a page group require separate qualification");
            auto* spaces = pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace));
            for (int j = 0; j < pdf_dict_len(ctx, spaces); ++j) {
                auto* key = pdf_dict_get_key(ctx, spaces, j);
                auto* space = pdf_dict_get_val(ctx, spaces, j);
                auto* colourant = pdf_array_get(ctx, space, 1);
                if (pdf_name_eq(ctx, key, PDF_NAME(DefaultCMYK)) || pdf_name_eq(ctx, key, PDF_NAME(DefaultRGB)) ||
                    pdf_name_eq(ctx, key, PDF_NAME(DefaultGray)) || pdf_array_len(ctx, space) != 4 ||
                    !pdf_name_eq(ctx, pdf_array_get(ctx, space, 0), PDF_NAME(Separation)) ||
                    !pdf_name_eq(ctx, pdf_array_get(ctx, space, 2), PDF_NAME(DeviceCMYK)) ||
                    !pdf_is_name(ctx, colourant) || pdf_name_eq(ctx, colourant, PDF_NAME(All)) ||
                    pdf_name_eq(ctx, colourant, PDF_NAME(None)))
                    fz_throw(ctx, FZ_ERROR_ARGUMENT, "unsupported /%s colour-space resource",
                             pdf_to_name(ctx, key));
                if (rule.name == pdf_to_name(ctx, colourant)) {
                    const bool same = objectHash(ctx, space) == rule.definitionHash;
                    if (!same)
                        fz_throw(ctx, FZ_ERROR_ARGUMENT, "different Separation definition for /%s",
                                 pdf_to_name(ctx, colourant));
                    seen = true;
                }
            }
            auto* states = pdf_dict_get(ctx, resources, PDF_NAME(ExtGState));
            for (int j = 0; j < pdf_dict_len(ctx, states); ++j) {
                auto* gs = pdf_dict_get_val(ctx, states, j);
                if (pdf_dict_get(ctx, gs, PDF_NAME(SMask)))
                    fz_throw(ctx, FZ_ERROR_ARGUMENT, "soft-mask graphics state");
                // ExtGState can also carry a font, even without a page-level
                // /Font category. Admit only the isolated state keys tested here.
                for (int k = 0; k < pdf_dict_len(ctx, gs); ++k) {
                    auto* key = pdf_dict_get_key(ctx, gs, k);
                    if (!pdf_name_eq(ctx, key, PDF_NAME(Type)) &&
                        !pdf_name_eq(ctx, key, PDF_NAME(OP)) && !pdf_name_eq(ctx, key, PDF_NAME(op)) &&
                        !pdf_name_eq(ctx, key, PDF_NAME(OPM)) && !pdf_name_eq(ctx, key, PDF_NAME(CA)) &&
                        !pdf_name_eq(ctx, key, PDF_NAME(ca)) && !pdf_name_eq(ctx, key, PDF_NAME(BM)))
                        fz_throw(ctx, FZ_ERROR_ARGUMENT, "unsupported /%s in ExtGState",
                                 pdf_to_name(ctx, key));
                }
            }
            proc = static_cast<EligibilityProcessor*>(pdf_new_processor(ctx, sizeof(EligibilityProcessor)));
            proc->inlineImage = false;
            proc->super.op_BI = recordInline;
            fz_cookie cookie{};
            pdf_process_contents(ctx, &proc->super, doc, resources, pdf_page_contents(ctx, page), &cookie, nullptr);
            pdf_close_processor(ctx, &proc->super);
            if (proc->inlineImage) fz_throw(ctx, FZ_ERROR_ARGUMENT, "inline image may consume current paint");
            if (errors || cookie.errors || cookie.incomplete)
                fz_throw(ctx, FZ_ERROR_FORMAT, "page content could not be verified");
            pdf_drop_processor(ctx, &proc->super);
            proc = nullptr;
            fz_drop_page(ctx, &page->super);
            page = nullptr;
        }
        if (!seen) fz_throw(ctx, FZ_ERROR_ARGUMENT, "qualified Separation not found");
        allowed = true;
    }
    fz_always(ctx) {
        if (proc) pdf_drop_processor(ctx, &proc->super);
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) {
        reason = "page " + std::to_string(pageNumber) + ": " + fz_convert_error(ctx, nullptr);
    }
    fz_drop_context(ctx);
    return allowed;
}

struct Snapshot {
    std::vector<std::string> spaces;
    std::vector<std::string> states;
    std::vector<std::string> forms;
    std::vector<int> formRefs;
    bool sharedSeparationRef = false;
    tt::Bytes rgb;
};

void printObject(fz_context* ctx, const char* label, pdf_obj* object) {
    char local[1024];
    size_t length = 0;
    char* text = pdf_sprint_obj(ctx, local, sizeof(local), &length, object, 1, 1);
    std::printf("  %s: %.*s\n", label, static_cast<int>(length), text);
    if (text != local) fz_free(ctx, text);
}

void printStream(fz_context* ctx, const char* label, pdf_obj* stream, bool binary = false) {
    fz_buffer* buffer = pdf_load_stream(ctx, stream);
    unsigned char* data = nullptr;
    const auto count = fz_buffer_storage(ctx, buffer, &data);
    if (binary) {
        std::printf("  %s: %zu bytes:", label, count);
        for (size_t i = 0; i < count; ++i) std::printf(" %02x", data[i]);
        std::puts("");
    } else {
        std::printf("  %s (%zu bytes):\n%.*s\n", label, count, static_cast<int>(count),
                    reinterpret_cast<const char*>(data));
    }
    fz_drop_buffer(ctx, buffer);
}

void inspectResources(fz_context* ctx, pdf_obj* resources, Snapshot* out, bool trace) {
    auto* spaces = pdf_dict_get(ctx, resources, PDF_NAME(ColorSpace));
    for (int i = 0; i < pdf_dict_len(ctx, spaces); ++i) {
        auto* candidate = pdf_dict_get_val(ctx, spaces, i);
        const auto hash = objectHash(ctx, candidate);
        CHECK(hash.size() == 64);
        out->spaces.push_back(hash);
        if (trace) {
            printObject(ctx, "space", pdf_resolve_indirect(ctx, candidate));
            auto* fn = pdf_array_get(ctx, candidate, 3);
            printObject(ctx, "transform", pdf_resolve_indirect(ctx, fn));
            if (pdf_is_stream(ctx, fn)) printStream(ctx, "decoded transform", fn, true);
        }
    }
    auto* states = pdf_dict_get(ctx, resources, PDF_NAME(ExtGState));
    for (int i = 0; i < pdf_dict_len(ctx, states); ++i)
        out->states.push_back(objectHash(ctx, pdf_dict_get_val(ctx, states, i)));
    auto* xobjects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
    for (int i = 0; i < pdf_dict_len(ctx, xobjects); ++i) {
        auto* form = pdf_dict_get_val(ctx, xobjects, i);
        const auto hash = objectHash(ctx, form); // includes nested resources and decoded streams
        CHECK(hash.size() == 64);
        out->forms.push_back(hash);
        out->formRefs.push_back(pdf_to_num(ctx, form));
        auto* local = pdf_dict_getp(ctx, form, "Resources/ColorSpace");
        for (int j = 0; j < pdf_dict_len(ctx, local); ++j) {
            const int number = pdf_to_num(ctx, pdf_dict_get_val(ctx, local, j));
            for (int k = 0; number > 0 && k < pdf_dict_len(ctx, spaces); ++k)
                out->sharedSeparationRef |= number == pdf_to_num(ctx, pdf_dict_get_val(ctx, spaces, k));
        }
        if (trace) {
            printObject(ctx, "Form dictionary", pdf_resolve_indirect(ctx, form));
            printStream(ctx, "decoded Form", form);
        }
    }
}

Snapshot inspect(const std::string& path, int index, bool trace = false) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    CHECK(ctx);
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    fz_pixmap* pixmap = nullptr;
    Snapshot out;
    fz_var(doc);
    fz_var(page);
    fz_var(pixmap);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path.c_str());
        page = pdf_load_page(ctx, doc, index);
        auto* resources = pdf_page_resources(ctx, page);
        if (trace) {
            auto* contents = pdf_page_contents(ctx, page);
            if (pdf_is_array(ctx, contents)) {
                for (int i = 0; i < pdf_array_len(ctx, contents); ++i)
                    printStream(ctx, "decoded page", pdf_array_get(ctx, contents, i));
            } else {
                printStream(ctx, "decoded page", contents);
            }
            printObject(ctx, "page resources", resources);
            auto* annots = pdf_dict_get(ctx, pdf_lookup_page_obj(ctx, doc, index), PDF_NAME(Annots));
            for (int i = 0; i < pdf_array_len(ctx, annots); ++i)
                printObject(ctx, "annotation appearance ref",
                            pdf_dict_getp(ctx, pdf_array_get(ctx, annots, i), "AP/N"));
        }
        inspectResources(ctx, resources, &out, trace);
        pixmap = fz_new_pixmap_from_page_number(ctx, &doc->super, index, fz_identity, fz_device_rgb(ctx), 0);
        CHECK(pixmap->n == 3 && pixmap->stride == pixmap->w * 3);
        out.rgb.assign(pixmap->samples, pixmap->samples + pixmap->stride * pixmap->h);
    }
    fz_always(ctx) {
        fz_drop_pixmap(ctx, pixmap);
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        std::fprintf(stderr, "inspect: %s\n", fz_convert_error(ctx, nullptr));
        std::exit(1);
    }
    fz_drop_context(ctx);
    std::sort(out.spaces.begin(), out.spaces.end());
    std::sort(out.states.begin(), out.states.end());
    std::sort(out.forms.begin(), out.forms.end());
    return out;
}

using Plates = std::map<std::string, tt::Bytes>;

Plates plates(PdfSeparationEngine& engine, int index, int width) {
    PageSeparation page;
    std::string error;
    CHECK(engine.extractPage(index, width, &page, &error));
    CHECK(page.widthPx == width && page.heightPx == width);
    Plates result;
    for (const auto& plane : page.planes)
        CHECK(result.emplace(plane.name, plane.pixels).second);
    return result;
}

void printDelta(const char* label, const tt::Bytes& before, const tt::Bytes& after, int components = 1) {
    CHECK(before.size() == after.size() && before.size() % components == 0);
    size_t changed = 0;
    for (size_t i = 0; i < before.size(); i += components)
        changed += !std::equal(before.begin() + i, before.begin() + i + components, after.begin() + i);
    std::printf(" %s=%zu", label, changed);
}

void delta(const Plates& before, const Plates& after, const Snapshot& a, const Snapshot& b) {
    CHECK(before.size() == after.size());
    std::printf("  changed pixels:");
    for (const auto& pair : before) printDelta(pair.first.c_str(), pair.second, after.at(pair.first));
    printDelta("RGB", a.rgb, b.rgb, 3);
    std::puts("");
}

void graphics(PdfSeparationEngine& before, PdfSeparationEngine& after, int index, bool trace) {
    PageObjects a, b;
    std::string error;
    CHECK(before.scanObjects(index, &a, &error) && after.scanObjects(index, &b, &error));
    CHECK(!a.truncated && !b.truncated && a.objects.size() == b.objects.size());
    for (size_t i = 0; i < a.objects.size(); ++i) {
        const auto& x = a.objects[i];
        const auto& y = b.objects[i];
        CHECK(x.kind == y.kind && x.x0 == y.x0 && x.y0 == y.y0 && x.x1 == y.x1 && x.y1 == y.y1);
        CHECK(x.fillOverprintKnown == y.fillOverprintKnown && x.fillOverprint == y.fillOverprint);
        CHECK(x.strokeOverprintKnown == y.strokeOverprintKnown && x.strokeOverprint == y.strokeOverprint);
        CHECK(x.opmKnown == y.opmKnown && x.opm == y.opm && x.alpha == y.alpha);
        CHECK(x.strokeWidthPt == y.strokeWidthPt);
        if (trace && x.fill.kind == ColorSpaceKind::Separation) {
            CHECK(y.fill.kind == ColorSpaceKind::Separation && x.fill.colorants == y.fill.colorants);
            std::printf("  observed fill at (%.0f,%.0f), %s: %.3f -> %.3f; op=%d OPM=%d alpha=%.2f\n",
                        x.x0, x.y0, x.fill.colorants.front().c_str(), x.fill.comps.front(), y.fill.comps.front(),
                        x.fillOverprint, x.opm, x.alpha);
        }
    }
}

int centre(const Plates& p, const char* ink, int x, int y, int width = pageSize) {
    return p.at(ink).at((width - y) * width + x);
}

bool guardedFilter(const std::string& source, const std::string& output, const Rule& rule,
                   int& count, std::string& error) {
    return eligible(source, rule, error) && runFilter(source, output, {rule}, &count, &error);
}

void runCase(Layout layout, const char* label, const fs::path& dir) {
    const auto source = (dir / "source.pdf").u8string();
    const auto output = (dir / "result.pdf").u8string();
    const auto diagnostic = (dir / "diagnostic.pdf").u8string();
    const auto correct = (dir / "isolated.pdf").u8string();
    const auto ambient = (dir / "ambient.pdf").u8string();
    writePdf(source, authored(layout, Tint::Source));
    writePdf(correct, authored(layout, Tint::Isolated));
    writePdf(ambient, authored(layout, Tint::Edited));
    const std::string sha = fileSha(source);
    const Rule rule{target, resourceSeparationHash(source, 0, "S"), 1.f, .65f};
    CHECK(rule.definitionHash.size() == 64);
    int count = 0;
    std::string reason;
    bool accepted = guardedFilter(source, output, rule, count, reason);
    CHECK(accepted == !hasForm(layout));
    std::printf("%s: %s\n", label, accepted ? "ACCEPT" : reason.c_str());
    if (!accepted) {
        CHECK(reason.find("Form XObject /F may use inherited page paint") != std::string::npos);
        CHECK(reason.find(layout == Layout::SharedPages ? "page 2:" : "page 1:") == 0);
        CHECK(count == 0 && !fs::exists(fs::u8path(output)) && fileSha(source) == sha);
        CHECK(runFilter(source, diagnostic, {rule}, &count, &reason)); // laboratory witness only
    }
    CHECK(count == (layout == Layout::SharedPages ? 6 : layout == Layout::Unrelated ? 4 : 2));
    const auto& rewritten = accepted ? output : diagnostic;
    PdfSeparationEngine a, b, intended, predicted;
    CHECK(a.loadDocument(source, &reason) && b.loadDocument(rewritten, &reason));
    CHECK(intended.loadDocument(correct, &reason) && predicted.loadDocument(ambient, &reason));
    std::vector<int> beforeShared, afterShared;
    for (int i = 0; i < a.pageCount(); ++i) {
        const auto sourceFacts = inspect(source, i);
        const auto resultFacts = inspect(rewritten, i);
        CHECK(sourceFacts.spaces == resultFacts.spaces && sourceFacts.states == resultFacts.states);
        CHECK(sourceFacts.forms == resultFacts.forms);
        CHECK(sourceFacts.sharedSeparationRef == (layout == Layout::SharedSpace));
        CHECK(sourceFacts.sharedSeparationRef == resultFacts.sharedSeparationRef);
        beforeShared.insert(beforeShared.end(), sourceFacts.formRefs.begin(), sourceFacts.formRefs.end());
        afterShared.insert(afterShared.end(), resultFacts.formRefs.begin(), resultFacts.formRefs.end());
        const auto before = plates(a, i, pageSize);
        const auto after = plates(b, i, pageSize);
        const bool affectedForm = leaks(layout) && !(layout == Layout::SharedPages && i == 0);
        CHECK(after == plates(predicted, i, pageSize));
        CHECK(resultFacts.rgb == inspect(ambient, i).rgb);
        CHECK((after == plates(intended, i, pageSize)) == !affectedForm);
        CHECK((resultFacts.rgb == inspect(correct, i).rgb) == !affectedForm);
        CHECK(before.size() == after.size());
        for (const auto& plane : before)
            if (plane.first != target) CHECK(plane.second == after.at(plane.first));
        CHECK(centre(before, target, 14, 14) == 255 && centre(after, target, 14, 14) == 165);
        CHECK(centre(before, target, 14, 28) == 255 && centre(after, target, 14, 28) == 165);
        if (hasForm(layout) && !(layout == Layout::SharedPages && i == 0)) {
            const int original = layout == Layout::SavedState ? 102 : 255;
            const int result = affectedForm ? 165 : original;
            CHECK(centre(before, target, 46, 14) == original && centre(after, target, 46, 14) == result);
            std::printf("  Form centre %d -> %d\n", original, result);
        }
        if (layout == Layout::Repeated)
            CHECK(centre(before, target, 76, 14) == 102 && centre(after, target, 76, 14) == 102);
        if (layout == Layout::Unrelated) {
            CHECK(centre(after, other, 46, 54) == 102);
            CHECK(centre(after, "Cyan", 14, 54) == 127);
        }
        graphics(a, b, i, false);
        delta(before, after, sourceFacts, resultFacts);
    }
    if (layout == Layout::SharedPages) {
        CHECK(beforeShared.size() == 2 && beforeShared[0] == beforeShared[1] && beforeShared[0] > 0);
        CHECK(afterShared.size() == 2 && afterShared[0] == afterShared[1] && afterShared[0] > 0);
    }
    CHECK(fileSha(source) == sha);
    a.closeDocument();
    b.closeDocument();
    intended.closeDocument();
    predicted.closeDocument();
    for (const auto& path : {source, output, diagnostic, correct, ambient}) fs::remove(fs::u8path(path));
}

void originalWitness(const fs::path& dir) {
    const auto source = (dir / "original-stage-a.pdf").u8string();
    const auto output = (dir / "original-stage-a-witness.pdf").u8string();
    const auto aliasOnly = (dir / "original-stage-a-alias-only.pdf").u8string();
    writePdf(source, makeFixture(true).pdf);
    const auto sha = fileSha(source);
    const std::vector<Rule> rules{
        {"OE3A Spot", resourceSeparationHash(source, 0, "S1"), 1.f, .65f},
        {"OE3A Stream Spot", resourceSeparationHash(source, 0, "S2"), 1.f, .5f}};
    std::string error;
    CHECK(!eligible(source, rules.front(), error) && error == "page 1: Form XObject /F may use inherited page paint");
    CHECK(!fs::exists(fs::u8path(output)));
    int count = 0;
    CHECK(runFilter(source, aliasOnly, {}, &count, &error) && count == 0);
    CHECK(runFilter(source, output, rules, &count, &error) && count == 5);
    PdfSeparationEngine a, b, control;
    CHECK(a.loadDocument(source, &error) && b.loadDocument(output, &error));
    CHECK(control.loadDocument(aliasOnly, &error));
    std::printf("\nOriginal Stage A negative (source SHA-256 %s)\n", sha.c_str());
    for (int i = 0; i < a.pageCount(); ++i) {
        std::printf("Page %d before:\n", i + 1);
        const auto beforeFacts = inspect(source, i, true);
        std::printf("Page %d after:\n", i + 1);
        const auto afterFacts = inspect(output, i, true);
        CHECK(beforeFacts.spaces == afterFacts.spaces && beforeFacts.states == afterFacts.states);
        if (i == 0) CHECK(!beforeFacts.forms.empty() && beforeFacts.forms == afterFacts.forms);
        else CHECK(afterFacts.forms.empty()); // Stage A page 2 never had a Form.
        const auto before = plates(a, i, 220);
        const auto after = plates(b, i, 220);
        CHECK(before == plates(control, i, 220) && beforeFacts.rgb == inspect(aliasOnly, i).rgb);
        for (const char* ink : {"Cyan", "Magenta", "Yellow", "Black"})
            CHECK(before.at(ink) == after.at(ink));
        delta(before, after, beforeFacts, afterFacts);
        graphics(a, b, i, true);
        if (i == 0) {
            constexpr char name[] = "OE3A Spot";
            CHECK(centre(before, name, 85, 85, 220) == 255 && centre(after, name, 85, 85, 220) == 165);
            CHECK(centre(before, name, 145, 85, 220) == 255 && centre(after, name, 145, 85, 220) == 165);
        }
    }
    CHECK(fileSha(source) == sha);
    a.closeDocument();
    b.closeDocument();
    control.closeDocument();
    fs::remove(fs::u8path(source));
    fs::remove(fs::u8path(output));
    fs::remove(fs::u8path(aliasOnly));
    std::puts("Original alias-only filter control: every process/spot plate and RGB byte identical.");
}

void extraGuards(const fs::path& dir) {
    const auto source = (dir / "guard-source.pdf").u8string();
    const auto output = (dir / "guard-output.pdf").u8string();
    struct Case {
        std::string spaceExtra;
        std::string resourcesExtra;
        const char* contentExtra;
        const char* reason;
    };
    const Case cases[] = {
        {"", "", "BI /W 1 /H 1 /IM true /BPC 1 ID \x80\nEI", "inline image may consume current paint"},
        {" /Conflict " + tt::sepCs(target, "0 0 1 0"), "", "", "different Separation definition for /A1 Target"},
        {"", " /ExtGState << /Text << /Font [<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> 12] >> >>",
         "", "unsupported /Font in ExtGState"}
    };
    for (const auto& test : cases) {
        tt::MiniPdf pdf;
        const std::string space = " /S " + tt::sepCs(target, "0 1 0 0");
        const std::string content = std::string("/S cs 1 scn 8 8 12 12 re f ") + test.contentExtra;
        pdf.page(content, "/ColorSpace <<" + space + test.spaceExtra + " >>" + test.resourcesExtra);
        writePdf(source, pdf.build());
        const auto sha = fileSha(source);
        const Rule rule{target, resourceSeparationHash(source, 0, "S"), 1.f, .65f};
        std::string reason;
        int replaced = 0;
        CHECK(!guardedFilter(source, output, rule, replaced, reason));
        CHECK(reason == std::string("page 1: ") + test.reason);
        CHECK(!fs::exists(fs::u8path(output)) && replaced == 0 && fileSha(source) == sha);
        std::printf("extra guard: %s\n", reason.c_str());
    }
    fs::remove(fs::u8path(source));
}

} // namespace

int runFormIsolationMatrix() {
    const auto dir = fs::temp_directory_path() / ("oe3a-stage-a1-" + std::to_string(GetCurrentProcessId()));
    CHECK(fs::create_directory(dir));
    std::puts("Stage A1: guarded decisions; rejected cases rewritten only as separate laboratory witnesses");
    runCase(Layout::Direct, "direct", dir);
    runCase(Layout::Explicit, "explicit internal colour", dir);
    runCase(Layout::Inherited, "inherited colour", dir);
    runCase(Layout::SharedSpace, "shared indirect Separation", dir);
    runCase(Layout::SameName, "different Separation, same colourant", dir);
    runCase(Layout::Repeated, "repeated 100% and 40% invocations", dir);
    runCase(Layout::SharedPages, "Form shared across pages", dir);
    runCase(Layout::Nested, "nested inherited Form", dir);
    runCase(Layout::SavedState, "explicit q/Q isolation", dir);
    runCase(Layout::Unrelated, "unrelated process and spot", dir);
    extraGuards(dir);
    originalWitness(dir);
    CHECK(fs::remove(dir));
    std::puts("Stage A1 matrix passed; original negative preserved.");
    return 0;
}

int runProductionFormGate() {
    const auto dir = fs::temp_directory_path() / ("oe3a-production-forms-" + std::to_string(GetCurrentProcessId()));
    CHECK(fs::create_directory(dir));
    const auto source = (dir / "source.pdf").u8string();
    const auto output = (dir / "output.pdf").u8string();
    writePdf(source, authored(Layout::Direct, Tint::Source));
    const auto context = inspectSpotTintEligibility(source);
    CHECK(context.eligible());
    InkComponent sample;
    sample.name = target;
    sample.value = 1;
    const auto qualified = makeSpotTintReplacement(sample, .65f, context, nullptr);
    CHECK(qualified);
    const auto reject = [&](const std::string& bytes, int pages) {
        writePdf(source, bytes);
        const auto current = inspectSpotTintEligibility(source);
        CHECK(!current.eligible() && current.reason.find("Form XObject") != std::string::npos);
        CHECK(!makeSpotTintReplacement(sample, .65f, current, nullptr));
        const auto ops = pexport::makeWinFileOps();
        pexport::FileStat stamp;
        CHECK(ops->stat(source, &stamp).ok);
        std::string error;
        CHECK(!replaceColorsInFile(source, output, {*qualified}, -1, nullptr, &error) && error == current.reason);
        CHECK(!fs::exists(fs::u8path(output)));
        CHECK(!saveVerifiedReplacement(source, output, stamp, pages, {*qualified}, {}, ops, nullptr, &error));
        CHECK(error == current.reason && !fs::exists(fs::u8path(output)));
        CHECK(tt::readFile(source) == tt::Bytes(bytes.begin(), bytes.end()));
        std::printf("Production rejected before rewrite: %s\n", error.c_str());
    };
    for (const auto layout : {Layout::Explicit, Layout::Inherited, Layout::SharedSpace, Layout::SameName,
                             Layout::Repeated, Layout::SharedPages, Layout::Nested, Layout::SavedState})
        reject(authored(layout, Tint::Source), layout == Layout::SharedPages ? 3 : 1);
    reject(makeFixture(true).pdf, 2);
    fs::remove(fs::u8path(source));
    CHECK(fs::remove(dir));
    return 0;
}

} // namespace oe3a
