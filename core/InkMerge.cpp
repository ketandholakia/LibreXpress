#include "InkMerge.h"

#include "MupdfContext.h"
#include "ObjectModel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

#if PDFFIX_HAVE_MUPDF
extern "C" {
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
}
#endif

namespace pdffix {
namespace {

/** Specification section 5.3: the tint two inks give on one plate. The only place this formula exists. */
inline double combineTints(double a, double b) { return 1.0 - (1.0 - a) * (1.0 - b); }

std::mutex gHookMutex;
std::function<void(const char*)> gHook;

struct Cancelled {};
struct MergeFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/** Every place the work can stop: tells a test which step runs, then honours cancellation. */
void checkpoint(const char* step, const CancellationToken& cancel) {
    std::function<void(const char*)> hook;
    {
        std::lock_guard<std::mutex> lock(gHookMutex);
        hook = gHook;
    }
    if (hook) hook(step);
    if (cancel.isCancellationRequested()) throw Cancelled{};
}

std::string quoted(const std::string& name) { return "\"" + name + "\""; }

using InkMap = std::map<std::string, std::string>;

/** Refusals that need no document. */
void checkRequest(const InkMergeRequest& request, std::vector<std::string>* blockers) {
    if (request.sourceToTarget.empty()) blockers->push_back("Choose an ink to merge and the ink that receives it.");
    for (const auto& [source, target] : request.sourceToTarget) {
        for (const std::string& ink : {source, target})
            if (!isMergeableInk(ink))
                blockers->push_back(ink.empty() ? "An ink name is empty."
                                                : quoted(ink) + " is a process or special ink and cannot be merged.");
        if (source == target) blockers->push_back(quoted(source) + " cannot be merged into itself.");
        else if (request.sourceToTarget.count(target))
            blockers->push_back(quoted(target) + " is both removed and used as a target. Merge in one step instead.");
    }
}

/** How the inks of one colour space change: old ink i goes to position slot[i] of `names`. */
struct InkPlan {
    std::vector<std::string> names;
    std::vector<int> slot;
    bool combines = false;  // two or more tints meet in one position
};

InkPlan planInks(const std::vector<std::string>& names, const InkMap& mapping) {
    InkPlan plan;
    std::vector<std::string> result(names.size());  // the name each old ink prints as
    std::vector<bool> keeps(names.size(), true);
    std::map<std::string, size_t> home;             // target -> the old position it is written to
    for (size_t i = 0; i < names.size(); ++i) {
        const auto found = mapping.find(names[i]);
        result[i] = found == mapping.end() ? names[i] : found->second;
        if (found == mapping.end()) continue;
        const auto target = std::find(names.begin(), names.end(), found->second);
        const size_t position = target != names.end() ? static_cast<size_t>(target - names.begin()) : i;
        const auto entry = home.emplace(found->second, position).first;
        keeps[i] = entry->second == i;
    }
    std::vector<int> newIndex(names.size(), -1);
    for (size_t i = 0; i < names.size(); ++i)
        if (keeps[i]) {
            newIndex[i] = static_cast<int>(plan.names.size());
            plan.names.push_back(result[i]);
        }
    for (size_t i = 0; i < names.size(); ++i)
        plan.slot.push_back(keeps[i] ? newIndex[i] : newIndex[home[result[i]]]);
    plan.combines = plan.names.size() < names.size();
    return plan;
}

/** The new tints. A position fed by one ink keeps that tint bit for bit. */
std::vector<float> mergeTints(const InkPlan& plan, const float* tints, size_t count) {
    std::vector<double> sum(plan.names.size(), 0.0);
    std::vector<int> used(plan.names.size(), 0);
    for (size_t i = 0; i < plan.slot.size(); ++i) {
        const double tint = i < count ? tints[i] : 0.0;
        const size_t slot = static_cast<size_t>(plan.slot[i]);
        // Only a combined tint has to be brought into range first; 5.3 is defined for 0 to 1.
        if (!used[slot]++) sum[slot] = tint;
        else sum[slot] = combineTints(std::clamp(sum[slot], 0.0, 1.0), std::clamp(tint, 0.0, 1.0));
    }
    std::vector<float> out(sum.size());
    for (size_t i = 0; i < sum.size(); ++i)
        out[i] = static_cast<float>(used[i] > 1 ? std::clamp(sum[i], 0.0, 1.0) : sum[i]);
    return out;
}

}  // namespace

bool isMergeableInk(const std::string& ink) {
    static const std::set<std::string> special = {"", "Cyan", "Magenta", "Yellow", "Black", "All", "None"};
    return !special.count(ink);
}

std::string describeInkMerge(const std::string& source, const std::string& target) {
    return "Merge " + quoted(source) + " into " + quoted(target) + " (all pages)";
}

void setInkMergeStepHookForTest(std::function<void(const char* step)> hook) {
    std::lock_guard<std::mutex> lock(gHookMutex);
    gHook = std::move(hook);
}

MergedPlateDifference compareMergedPlates(const PageSeparation& original, const PageSeparation& merged,
                                          const std::map<std::string, std::string>& sourceToTarget) {
    using Kind = MergedPlateDifference::Kind;
    const auto differs = [](Kind kind, const std::string& plate, const std::string& note) {
        MergedPlateDifference result;
        result.kind = kind;
        result.plate = plate;
        result.note = note;
        return result;
    };
    const size_t pixels = static_cast<size_t>(std::max(0, original.widthPx)) *
                          static_cast<size_t>(std::max(0, original.heightPx));
    if (!pixels || original.widthPx != merged.widthPx || original.heightPx != merged.heightPx)
        return differs(Kind::Layout, {}, "The two renders have different sizes.");

    std::map<std::string, const InkPlane*> before, after;
    for (const auto& [page, plates] : {std::make_pair(&original, &before), std::make_pair(&merged, &after)})
        for (const InkPlane& plate : page->planes)
            if (plate.pixels.size() != pixels || !plates->emplace(plate.name, &plate).second)
                return differs(Kind::Layout, plate.name, "A plate has invalid pixels or a duplicate name.");

    std::map<std::string, std::vector<const InkPlane*>> groups;  // target -> source plates of this page
    for (const auto& [source, target] : sourceToTarget) {
        if (after.count(source)) return differs(Kind::SourceLeft, source, "The ink is still in the result.");
        const auto plate = before.find(source);
        if (plate == before.end()) continue;
        const auto other = before.find(target);
        if (plate->second->kind != kInkSpot || (other != before.end() && other->second->kind != kInkSpot))
            return differs(Kind::Layout, source, "Only spot plates can be merged.");
        groups[target].push_back(plate->second);
    }
    for (const auto& [name, plate] : after) {
        const auto same = before.find(name);
        if (same == before.end() ? !groups.count(name) : same->second->kind != plate->kind)
            return differs(Kind::PlateAdded, name, "The result has a plate the original does not have.");
    }

    const std::vector<uint8_t> blank(pixels, 0);  // a missing plate prints nothing
    const auto pixelsOf = [&blank](const std::map<std::string, const InkPlane*>& plates, const std::string& name)
        -> const std::vector<uint8_t>& {
        const auto found = plates.find(name);
        return found == plates.end() ? blank : found->second->pixels;
    };
    const auto at = [&original](MergedPlateDifference result, size_t pixel) {
        result.x = static_cast<int>(pixel % static_cast<size_t>(original.widthPx));
        result.y = static_cast<int>(pixel / static_cast<size_t>(original.widthPx));
        return result;
    };
    for (const auto& [name, plate] : before) {
        if (sourceToTarget.count(name) || groups.count(name)) continue;
        const auto& now = pixelsOf(after, name);
        if (plate->pixels == now) continue;
        const auto first = std::mismatch(plate->pixels.begin(), plate->pixels.end(), now.begin()).first;
        return at(differs(Kind::OtherPlate, name, "A plate outside the merge changed."),
                  static_cast<size_t>(first - plate->pixels.begin()));
    }
    for (const auto& [target, sources] : groups) {
        const auto& under = pixelsOf(before, target);
        const auto& now = pixelsOf(after, target);
        for (size_t i = 0; i < pixels; ++i) {
            int inked = under[i] ? 1 : 0;
            int level = under[i];
            for (const InkPlane* source : sources)
                if (source->pixels[i]) {
                    ++inked;
                    level = source->pixels[i];
                }
            if (inked < 2) {
                if (now[i] == level) continue;
            } else {
                double expected = under[i] / 255.0;
                for (const InkPlane* source : sources) expected = combineTints(expected, source->pixels[i] / 255.0);
                if (std::fabs(now[i] - expected * 255.0) <= 2.0 + 1e-6) continue;
            }
            auto result = at(differs(Kind::TargetPlate, target, "Separate objects overlap."), i);
            // With no source ink at this pixel, an object that contains the source removed the ink below it.
            const auto strongest = std::max_element(sources.begin(), sources.end(),
                [i](const InkPlane* a, const InkPlane* b) { return a->pixels[i] < b->pixels[i]; });
            result.source = (*strongest)->name;
            return result;
        }
    }
    return {};
}

#if !PDFFIX_HAVE_MUPDF

bool previewInkMerge(const std::string&, const InkMergeRequest&, InkMergeReport*, std::string* error,
                     const CancellationToken&) {
    if (error) *error = "Merging inks requires MuPDF.";
    return false;
}

bool applyInkMerge(const std::string&, const std::string&, const InkMergeRequest&, const CancellationToken&,
                   const std::shared_ptr<pexport::IFileOps>&, const pexport::FileStat*, InkMergeReport*,
                   PdfPublishResult* publishResult, std::string* error) {
    if (publishResult) *publishResult = {};
    if (error) *error = "Merging inks requires MuPDF.";
    return false;
}

#else

namespace {

constexpr int kMaxDepth = 48;
constexpr size_t kMaxDefinitionBytes = 1u << 20;      // one tint transform or lookup table
constexpr size_t kMaxFunctionBytes = 1u << 20;        // specification section 5.4
constexpr double kVerifyDpi = 300.0;                  // a 0.25 pt trap still covers a pixel
constexpr double kUntouchedDpi = 100.0;               // pages without any merged ink
constexpr double kMaxVerifyPixels = 64000000.0;       // as PdfSeparationEngine::extractPage
constexpr size_t kMaxBandBytes = 16u << 20;
constexpr size_t kMaxListedPages = 10;

/**
 * Runs MuPDF calls and turns a MuPDF error into a C++ exception. MuPDF errors are longjmps, so `f`
 * must not create C++ objects that own anything; everything around it may use C++ freely.
 */
template <class F>
void guarded(fz_context* ctx, F f) {
    char message[256] = {};
    bool failed = false;
    fz_try(ctx) { f(); }
    fz_catch(ctx) {
        std::snprintf(message, sizeof(message), "%s", fz_convert_error(ctx, nullptr));
        failed = true;
    }
    if (failed) throw MergeFailure(message);
}

/** Read access to PDF objects. Every pointer it returns is borrowed from the document. */
struct Pdf {
    fz_context* ctx = nullptr;

    pdf_obj* get(pdf_obj* dict, pdf_obj* key) const {
        pdf_obj* out = nullptr;
        guarded(ctx, [&] { out = pdf_dict_get(ctx, dict, key); });
        return out;
    }
    pdf_obj* get(pdf_obj* dict, const std::string& key) const {
        pdf_obj* out = nullptr;
        const char* text = key.c_str();
        guarded(ctx, [&] { out = pdf_dict_gets(ctx, dict, text); });
        return out;
    }
    pdf_obj* inherited(pdf_obj* page, pdf_obj* key) const {
        pdf_obj* out = nullptr;
        guarded(ctx, [&] { out = pdf_dict_get_inheritable(ctx, page, key); });
        return out;
    }
    int entries(pdf_obj* dict) const {
        int out = 0;
        guarded(ctx, [&] { out = pdf_is_dict(ctx, dict) ? pdf_dict_len(ctx, dict) : 0; });
        return out;
    }
    std::string key(pdf_obj* dict, int i) const {
        const char* out = "";
        guarded(ctx, [&] { out = pdf_to_name(ctx, pdf_dict_get_key(ctx, dict, i)); });
        return out;
    }
    pdf_obj* value(pdf_obj* dict, int i) const {
        pdf_obj* out = nullptr;
        guarded(ctx, [&] { out = pdf_dict_get_val(ctx, dict, i); });
        return out;
    }
    int length(pdf_obj* array) const {
        int out = 0;
        guarded(ctx, [&] { out = pdf_is_array(ctx, array) ? pdf_array_len(ctx, array) : 0; });
        return out;
    }
    pdf_obj* item(pdf_obj* array, int i) const {
        pdf_obj* out = nullptr;
        guarded(ctx, [&] { out = pdf_array_get(ctx, array, i); });
        return out;
    }
    std::string name(pdf_obj* obj) const {
        const char* out = "";
        guarded(ctx, [&] { out = pdf_to_name(ctx, obj); });  // "" when it is not a name
        return out;
    }
    int number(pdf_obj* obj) const {
        int out = 0;
        guarded(ctx, [&] { out = pdf_to_int(ctx, obj); });
        return out;
    }
    bool isStream(pdf_obj* ref) const {
        int out = 0;
        guarded(ctx, [&] { out = pdf_is_stream(ctx, ref); });
        return out != 0;
    }
    bool isDict(pdf_obj* obj) const {
        int out = 0;
        guarded(ctx, [&] { out = pdf_is_dict(ctx, obj); });
        return out != 0;
    }
    pdf_obj* resolved(pdf_obj* obj) const {
        pdf_obj* out = nullptr;
        guarded(ctx, [&] { out = pdf_resolve_indirect_chain(ctx, obj); });
        return out;
    }
    std::vector<std::string> names(pdf_obj* array) const {
        std::vector<std::string> out;
        for (int i = 0, n = length(array); i < n; ++i) out.push_back(name(item(array, i)));
        return out;
    }
};

/** Owns references to PDF objects that must outlive changes to the document. */
class Keeper {
public:
    explicit Keeper(fz_context* ctx) : ctx_(ctx) {}
    Keeper(const Keeper&) = delete;
    Keeper& operator=(const Keeper&) = delete;
    ~Keeper() {
        for (pdf_obj* obj : objects_) pdf_drop_obj(ctx_, obj);
    }
    pdf_obj* keep(pdf_obj* obj) { return adopt(pdf_keep_obj(ctx_, obj)); }
    pdf_obj* adopt(pdf_obj* obj) {
        try {
            objects_.push_back(obj);
        } catch (...) {
            pdf_drop_obj(ctx_, obj);
            throw;
        }
        return obj;
    }

private:
    fz_context* ctx_;
    std::vector<pdf_obj*> objects_;
};

// ---- what one content stream does with colour -------------------------------------------------------------------

enum class Op : uint8_t {
    Save, Restore, SelectFill, SelectStroke, TintFill, TintStroke, DeviceFill, DeviceStroke,
    PaintFill, PaintStroke, PaintBoth, InlineImage,
};
struct Event {
    Op op;
    int name;  // index into ContentUse::names, or -1
};
struct ContentUse {
    std::vector<Event> events;
    std::vector<std::string> names;
    int errors = 0;
    bool outOfMemory = false;

    void add(Op op, const char* text = nullptr) noexcept {
        try {
            int index = -1;
            if (text) {
                const auto found = std::find(names.begin(), names.end(), text);
                index = static_cast<int>(found - names.begin());
                if (found == names.end()) names.emplace_back(text);
            }
            // A run of paint operators says nothing new.
            if (op >= Op::PaintFill && op <= Op::PaintBoth && !events.empty() && events.back().op == op) return;
            events.push_back({op, index});
        } catch (...) {
            outOfMemory = true;
        }
    }
};

struct UseProcessor {
    pdf_processor super;
    ContentUse* use;
};
void note(pdf_processor* p, Op op, const char* name = nullptr) { reinterpret_cast<UseProcessor*>(p)->use->add(op, name); }

/** Lists the colour operators of a content stream without following nested artwork. */
ContentUse readContent(fz_context* ctx, pdf_document* doc, pdf_obj* contents, pdf_obj* resources) {
    ContentUse use;
    ContentUse* out = &use;
    UseProcessor* proc = nullptr;
    fz_cookie cookie = {};
    fz_var(proc);
    guarded(ctx, [&] {
        fz_try(ctx) {
            proc = static_cast<UseProcessor*>(pdf_new_processor(ctx, sizeof(UseProcessor)));
            proc->use = out;
            pdf_processor& p = proc->super;
            p.op_q = [](fz_context*, pdf_processor* q) { note(q, Op::Save); };
            p.op_Q = [](fz_context*, pdf_processor* q) { note(q, Op::Restore); };
            p.op_cs = [](fz_context*, pdf_processor* q, const char* n, fz_colorspace*) { note(q, Op::SelectFill, n); };
            p.op_CS = [](fz_context*, pdf_processor* q, const char* n, fz_colorspace*) { note(q, Op::SelectStroke, n); };
            p.op_sc_color = [](fz_context*, pdf_processor* q, int, float*) { note(q, Op::TintFill); };
            p.op_SC_color = [](fz_context*, pdf_processor* q, int, float*) { note(q, Op::TintStroke); };
            p.op_g = [](fz_context*, pdf_processor* q, float) { note(q, Op::DeviceFill); };
            p.op_G = [](fz_context*, pdf_processor* q, float) { note(q, Op::DeviceStroke); };
            p.op_rg = [](fz_context*, pdf_processor* q, float, float, float) { note(q, Op::DeviceFill); };
            p.op_RG = [](fz_context*, pdf_processor* q, float, float, float) { note(q, Op::DeviceStroke); };
            p.op_k = [](fz_context*, pdf_processor* q, float, float, float, float) { note(q, Op::DeviceFill); };
            p.op_K = [](fz_context*, pdf_processor* q, float, float, float, float) { note(q, Op::DeviceStroke); };
            const auto fill = [](fz_context*, pdf_processor* q) { note(q, Op::PaintFill); };
            const auto stroke = [](fz_context*, pdf_processor* q) { note(q, Op::PaintStroke); };
            const auto both = [](fz_context*, pdf_processor* q) { note(q, Op::PaintBoth); };
            p.op_f = fill; p.op_F = fill; p.op_fstar = fill;
            p.op_S = stroke; p.op_s = stroke;
            p.op_B = both; p.op_Bstar = both; p.op_b = both; p.op_bstar = both;
            p.op_TJ = [](fz_context*, pdf_processor* q, pdf_obj*) { note(q, Op::PaintFill); };
            const auto text = [](fz_context*, pdf_processor* q, char*, size_t) { note(q, Op::PaintFill); };
            p.op_Tj = text; p.op_squote = text;
            p.op_dquote = [](fz_context*, pdf_processor* q, float, float, char*, size_t) { note(q, Op::PaintFill); };
            p.op_BI = [](fz_context*, pdf_processor* q, fz_image*, const char* n) { note(q, Op::InlineImage, n); };
            p.op_Do_form = [](fz_context*, pdf_processor* q, const char*, pdf_obj*) { note(q, Op::PaintBoth); };
            p.op_Do_image = [](fz_context*, pdf_processor* q, const char*, fz_image*) { note(q, Op::PaintFill); };
            if (contents) pdf_process_contents(ctx, &p, doc, resources, contents, &cookie, nullptr);
            pdf_close_processor(ctx, &p);
        }
        fz_always(ctx) { pdf_drop_processor(ctx, proc ? &proc->super : nullptr); }
        fz_catch(ctx) { fz_rethrow(ctx); }
    });
    if (use.outOfMemory) throw MergeFailure("Not enough memory to read the page content.");
    use.errors = cookie.errors;
    return use;
}

/** A processor that hands every operator to `chain`, which the caller closes and drops. */
template <class Processor>
Processor* newPassThrough(fz_context* ctx, pdf_processor* chain) {
    auto* filter = static_cast<Processor*>(pdf_new_processor(ctx, sizeof(Processor)));
    filter->super.chain = chain;
    filter->super.requirements = chain->requirements;
    filter->super.drop_processor = [](fz_context*, pdf_processor*) {};
    return filter;
}

/** Everything a content stream does except its tint values, as one line. */
std::string contentWithoutTints(fz_context* ctx, pdf_document* doc, pdf_obj* contents, pdf_obj* resources) {
    fz_buffer* buffer = nullptr;
    pdf_processor *writer = nullptr, *filter = nullptr;
    unsigned char* data = nullptr;
    size_t size = 0;
    fz_cookie cookie = {};
    fz_var(buffer); fz_var(writer); fz_var(filter);
    guarded(ctx, [&] {
        fz_try(ctx) {
            buffer = fz_new_buffer(ctx, 4096);
            writer = pdf_new_buffer_processor(ctx, buffer, 0, 1);
            struct Plain { pdf_processor super; };
            filter = &newPassThrough<Plain>(ctx, writer)->super;
            filter->op_sc_color = [](fz_context*, pdf_processor*, int, float*) {};
            filter->op_SC_color = [](fz_context*, pdf_processor*, int, float*) {};
            pdf_process_contents(ctx, filter, doc, resources, contents, &cookie, nullptr);
            pdf_close_processor(ctx, filter);
            size = fz_buffer_storage(ctx, buffer, &data);
        }
        fz_always(ctx) {
            pdf_drop_processor(ctx, filter);
            pdf_drop_processor(ctx, writer);
        }
        fz_catch(ctx) {
            fz_drop_buffer(ctx, buffer);
            fz_rethrow(ctx);
        }
    });
    const size_t hash = std::hash<std::string_view>{}({reinterpret_cast<const char*>(data), size});
    fz_drop_buffer(ctx, buffer);
    return "content " + std::to_string(size) + " " + std::to_string(hash);
}

// ---- colour spaces ----------------------------------------------------------------------------------------------

/** One Separation or DeviceN colour space, or an Indexed or Pattern space built on one. */
struct Space {
    enum class Family { Separation, DeviceN, Indexed, Pattern };
    Family family = Family::Separation;
    pdf_obj* obj = nullptr;            // kept by the inspection
    std::vector<std::string> names;    // Indexed and Pattern: the names of the space below
    bool affected = false;             // names a source ink
    bool selected = false;             // some content selects it
    int page = 0;
    InkPlan plan;
    pdf_obj* replacement = nullptr;    // kept by the inspection
    bool shrinks() const {
        return affected && (family == Family::Separation || family == Family::DeviceN) &&
               plan.names.size() < names.size();
    }
};

enum class Where { Page, Form, Gradient, Image, Pattern, Type3, SoftMask, Annotation, Indexed, Default };

const char* whereText(Where where) {
    switch (where) {
        case Where::Gradient: return "in a gradient";
        case Where::Image: return "in an image";
        case Where::Pattern: return "in a tiling pattern";
        case Where::Type3: return "in a Type 3 font";
        case Where::SoftMask: return "in a soft mask";
        case Where::Annotation: return "in an annotation";
        case Where::Indexed: return "in an indexed colour";
        case Where::Default: return "as a default colour space";
        default: return "in the artwork";
    }
}

struct InkSource {
    pdf_obj* space = nullptr;
    int channel = 0;
};

/** Reads everything the pages can print from and decides what a merge would have to change. */
class Inspection {
public:
    /** With `withArtwork`, also fills `artwork`. */
    Inspection(fz_context* ctx, pdf_document* doc, const InkMap& mapping, const CancellationToken& cancel,
               bool withArtwork = false)
        : keeper(ctx), pdf{ctx}, doc_(doc), mapping_(mapping), cancel_(cancel), withArtwork_(withArtwork) {
        for (const auto& [source, target] : mapping) {
            watched_.insert(source);
            watched_.insert(target);
        }
    }

    struct Occurrence {
        pdf_obj* dict;
        std::string key;
        Space* space;
    };
    struct Content {
        pdf_obj* holder = nullptr;     // the page or the Form stream
        pdf_obj* resources = nullptr;
        bool isPage = false;
        int page = 0;
        int errors = 0;
        std::map<std::string, const Space*> shrinking;  // resource name -> space that loses an operand
    };

    Keeper keeper;
    Pdf pdf;
    int pages = 0;
    std::vector<std::map<std::string, InkSource>> pageInks;  // every spot ink a page can print, with nested artwork
    std::set<std::string> inks;
    std::vector<Occurrence> occurrences;
    std::vector<pdf_obj*> attributeOnly;  // DeviceN spaces that name a source only in their attributes
    std::vector<Content> contents;
    std::map<std::string, pdf_obj*> definitions;  // watched ink -> its Separation space
    std::set<std::string> artwork;  // what a merge must not touch: content without tints, and graphics states
    std::vector<std::string> blockers;
    int plainColours = 0, mixedColours = 0, combined = 0;

    void run() {
        guarded(pdf.ctx, [&] { pages = pdf_count_pages(pdf.ctx, doc_); });
        pageInks.resize(static_cast<size_t>(std::max(0, pages)));
        for (page_ = 0; page_ < pages; ++page_) {
            checkpoint("inspect", cancel_);
            seenOnPage_.clear();
            pdf_obj* page = nullptr;
            guarded(pdf.ctx, [&] { page = pdf_lookup_page_obj(pdf.ctx, doc_, page_); });
            pdf_obj* resources = pdf.inherited(page, PDF_NAME(Resources));
            readStream(page, pdf.get(page, PDF_NAME(Contents)), resources, Where::Page);
            walkResources(resources, Where::Page, 0);
            pdf_obj* annotations = pdf.get(page, PDF_NAME(Annots));
            for (int i = 0, n = pdf.length(annotations); i < n; ++i)
                walkAppearance(pdf.get(pdf.item(annotations, i), PDF_NAME(AP)), 0);
            const std::string plate = pdf.name(pdf.get(pdf.get(page, "SeparationInfo"), "DeviceColorant"));
            if (watched_.count(plate))
                block("separated:" + plate, quoted(plate) + " has its own pre-separated page (page " + pageText() +
                      "), so it cannot be merged.");
        }
        page_ = 0;
        pdf_obj* form = nullptr;
        guarded(pdf.ctx, [&] {
            form = pdf_dict_getp(pdf.ctx, pdf_trailer(pdf.ctx, doc_), "Root/AcroForm/DR");
        });
        seenOnPage_.clear();
        if (pages > 0) walkResources(form, Where::Annotation, 0);
        finish();
    }

private:
    pdf_document* doc_;
    const InkMap& mapping_;
    const CancellationToken& cancel_;
    const bool withArtwork_;
    std::set<std::string> watched_;
    int page_ = 0;
    std::set<std::pair<const void*, Where>> seenOnPage_;
    std::set<std::pair<const void*, const void*>> readStreams_;
    std::set<std::pair<const void*, std::string>> seenOccurrences_;
    std::map<const void*, size_t> contentOf_;
    std::map<const void*, Space*> spaceOf_;
    std::map<std::string, std::unique_ptr<Space>> spaces_;  // by what they define, so that a repeat is one space
    std::map<std::string, std::string> definitionText_;
    std::set<std::string> blocked_;
    int inheritedTintPage_ = -1;

    std::string pageText() const { return std::to_string(page_ + 1); }

    void block(const std::string& id, const std::string& text) {
        if (blocked_.insert(id).second) blockers.push_back(text);
    }
    void blockUse(const Space& space, Where where) {
        for (const auto& name : space.names)
            if (mapping_.count(name))
                block(std::string("use:") + whereText(where) + ":" + name,
                      quoted(name) + " is used " + whereText(where) + " on page " + pageText() +
                          ". Merging cannot change that artwork yet.");
    }

    /** What an object says, with references followed and streams decoded, so that equal definitions read the same. */
    void describe(pdf_obj* obj, std::string* out, int depth, int* budget) const {
        if (--*budget < 0 || depth > 16) throw MergeFailure("A colour definition is too complex to compare.");
        fz_context* ctx = pdf.ctx;
        const bool stream = pdf.isStream(obj);
        obj = pdf.resolved(obj);
        int kind = 0;
        double real = 0;
        const char* text = nullptr;
        size_t size = 0;
        guarded(ctx, [&] {
            if (pdf_is_name(ctx, obj)) { kind = 1; text = pdf_to_name(ctx, obj); size = std::strlen(text); }
            else if (pdf_is_number(ctx, obj)) { kind = 2; real = pdf_to_real(ctx, obj); }
            else if (pdf_is_string(ctx, obj)) { kind = 3; text = pdf_to_string(ctx, obj, &size); }
            else if (pdf_is_array(ctx, obj)) kind = 4;
            else if (pdf_is_dict(ctx, obj)) kind = 5;
            else if (pdf_is_bool(ctx, obj)) { kind = 2; real = pdf_to_bool(ctx, obj); }
        });
        switch (kind) {
            case 1: *out += "/" + std::to_string(size) + ":" + std::string(text, size); return;
            case 2: {
                char number[40];
                std::snprintf(number, sizeof(number), "%.7g;", real);
                *out += number;
                return;
            }
            case 3:
                if (size > kMaxDefinitionBytes) throw MergeFailure("A colour definition is too large to compare.");
                *out += "(" + std::to_string(size) + ":" + std::string(text, size) + ")";
                return;
            case 4:
                *out += "[";
                for (int i = 0, n = pdf.length(obj); i < n; ++i) describe(pdf.item(obj, i), out, depth + 1, budget);
                *out += "]";
                return;
            case 5: break;
            default: *out += "null;"; return;
        }
        static const std::set<std::string> storage = {"Length", "Filter", "DecodeParms", "DL"};
        std::map<std::string, pdf_obj*> sorted;
        for (int i = 0, n = pdf.entries(obj); i < n; ++i) {
            const auto key = pdf.key(obj, i);
            if (!stream || !storage.count(key)) sorted.emplace(key, pdf.value(obj, i));
        }
        *out += "<<";
        for (const auto& [key, value] : sorted) {
            *out += "/" + std::to_string(key.size()) + ":" + key;
            describe(value, out, depth + 1, budget);
        }
        *out += ">>";
        if (stream) *out += "stream" + streamBytes(obj);
    }
    std::string streamBytes(pdf_obj* resolvedStream) const {
        fz_context* ctx = pdf.ctx;
        const int number = [&] {
            int n = 0;
            guarded(ctx, [&] { n = pdf_obj_parent_num(ctx, resolvedStream); });
            return n;
        }();
        fz_buffer* buffer = nullptr;
        unsigned char* data = nullptr;
        size_t size = 0;
        guarded(ctx, [&] {
            buffer = pdf_load_stream_number(ctx, doc_, number);
            size = fz_buffer_storage(ctx, buffer, &data);
        });
        if (size > kMaxDefinitionBytes) {
            fz_drop_buffer(ctx, buffer);
            throw MergeFailure("A colour definition is too large to compare.");
        }
        std::string out = "(" + std::to_string(size) + ":" + std::string(reinterpret_cast<const char*>(data), size) + ")";
        fz_drop_buffer(ctx, buffer);
        return out;
    }
    std::string textOf(pdf_obj* obj) const {
        std::string out;
        int budget = 20000;
        describe(obj, &out, 0, &budget);
        return out;
    }

    /** Remembers how a watched ink is defined and refuses a second, different definition. */
    void noteDefinition(const std::string& ink, pdf_obj* separation) {
        if (!watched_.count(ink)) return;
        if (pdf.length(separation) != 4) {
            block("definition:" + ink, quoted(ink) + " has a damaged colour definition on page " + pageText() + ".");
            return;
        }
        const std::string text = textOf(pdf.item(separation, 2)) + "|" + textOf(pdf.item(separation, 3));
        const auto known = definitionText_.emplace(ink, text);
        if (known.second) definitions[ink] = keeper.keep(separation);
        else if (known.first->second != text)
            block("definitions:" + ink, quoted(ink) + " has two different colour definitions in this PDF, so it "
                                                      "cannot be merged safely.");
    }

    void noteInk(const std::string& ink, pdf_obj* space, int channel) {
        if (!isMergeableInk(ink)) return;
        inks.insert(ink);
        auto& known = pageInks[static_cast<size_t>(page_)];
        if (!known.count(ink)) known[ink] = {keeper.keep(space), channel};
    }

    /** nullptr for a space without named inks. */
    Space* spaceFor(pdf_obj* obj) {
        const void* id = pdf.resolved(obj);
        const auto known = spaceOf_.find(id);
        Space* space = known == spaceOf_.end() ? nullptr : known->second;
        if (known == spaceOf_.end()) {
            space = readSpace(obj);
            keeper.keep(obj);  // the address identifies it, so it must stay taken
            spaceOf_[id] = space;
        }
        if (space) {
            pdf_obj* named = obj;
            if (space->family == Space::Family::Indexed || space->family == Space::Family::Pattern)
                named = pdf.item(obj, 1);
            for (size_t i = 0; i < space->names.size(); ++i) noteInk(space->names[i], named, static_cast<int>(i));
        }
        return space;
    }

    Space* readSpace(pdf_obj* obj) {
        if (pdf.length(obj) < 2) return nullptr;
        const std::string family = pdf.name(pdf.item(obj, 0));
        Space space;
        if (family == "Separation") {
            space.names = {pdf.name(pdf.item(obj, 1))};
            noteDefinition(space.names[0], obj);
        } else if (family == "DeviceN") {
            space.family = Space::Family::DeviceN;
            space.names = pdf.names(pdf.item(obj, 1));
            readAttributes(obj, space.names);
        } else if (family == "Indexed" || family == "Pattern") {
            space.family = family == "Indexed" ? Space::Family::Indexed : Space::Family::Pattern;
            const Space* below = readSpace(pdf.item(obj, 1));
            if (!below) return nullptr;
            space.names = below->names;
        } else {
            return nullptr;
        }
        space.affected = std::any_of(space.names.begin(), space.names.end(),
                                     [this](const std::string& name) { return mapping_.count(name) != 0; });
        if (space.affected) {
            std::set<std::string> once;
            for (const auto& name : space.names)
                if (watched_.count(name) && !once.insert(name).second)
                    block("twice:" + name, quoted(name) + " is listed twice in one mixed colour on page " + pageText() +
                          ", so it cannot be merged safely.");
            space.plan = planInks(space.names, mapping_);
        }
        space.page = page_;
        space.obj = keeper.keep(obj);
        auto& slot = spaces_[textOf(obj)];
        if (!slot) slot = std::make_unique<Space>(space);
        return slot.get();
    }

    void readAttributes(pdf_obj* deviceN, const std::vector<std::string>& names) {
        pdf_obj* attributes = pdf.item(deviceN, 4);
        pdf_obj* colorants = pdf.get(attributes, PDF_NAME(Colorants));
        bool mentions = false;
        for (int i = 0, n = pdf.entries(colorants); i < n; ++i) {
            const auto key = pdf.key(colorants, i);
            mentions |= mapping_.count(key) != 0;
            pdf_obj* separation = pdf.value(colorants, i);
            if (pdf.name(pdf.item(separation, 0)) == "Separation" && pdf.name(pdf.item(separation, 1)) == key)
                noteDefinition(key, separation);
        }
        pdf_obj* hints = pdf.get(attributes, "MixingHints");
        for (const char* table : {"Solidities", "DotGain"})
            for (int i = 0, n = pdf.entries(pdf.get(hints, table)); i < n; ++i)
                mentions |= mapping_.count(pdf.key(pdf.get(hints, table), i)) != 0;
        for (const auto& name : pdf.names(pdf.get(hints, "PrintingOrder"))) mentions |= mapping_.count(name) != 0;
        for (const auto& name : pdf.names(pdf.get(pdf.get(attributes, "Process"), "Components")))
            if (watched_.count(name))
                block("process:" + name, quoted(name) + " is listed as a process colour in a mixed colour on page " +
                                             pageText() + ", so it cannot be merged.");
        const bool named = std::any_of(names.begin(), names.end(),
                                       [this](const std::string& name) { return mapping_.count(name) != 0; });
        if (mentions && !named) attributeOnly.push_back(keeper.keep(deviceN));
    }

    /** Artwork whose colour space a merge cannot rewrite. */
    void fixedUse(pdf_obj* space, Where where) {
        const Space* found = spaceFor(space);
        if (found && found->affected) blockUse(*found, where);
    }

    static Where inside(Where outer, Where inner) {
        return outer == Where::Page || outer == Where::Form ? inner : outer;
    }

    void walkResources(pdf_obj* resources, Where where, int depth) {
        if (!pdf.isDict(resources)) return;
        if (depth > kMaxDepth) throw MergeFailure("Artwork is nested too deeply.");
        if (!seenOnPage_.insert({pdf.resolved(resources), where}).second) return;
        checkpoint("inspect", cancel_);

        pdf_obj* spaces = pdf.get(resources, PDF_NAME(ColorSpace));
        for (int i = 0, n = pdf.entries(spaces); i < n; ++i) {
            Space* space = spaceFor(pdf.value(spaces, i));
            if (!space || !space->affected) continue;
            const auto key = pdf.key(spaces, i);
            if (key == "DefaultGray" || key == "DefaultRGB" || key == "DefaultCMYK") blockUse(*space, Where::Default);
            if (seenOccurrences_.insert({pdf.resolved(spaces), key}).second)
                occurrences.push_back({keeper.keep(spaces), key, space});
        }

        pdf_obj* shadings = pdf.get(resources, PDF_NAME(Shading));
        for (int i = 0, n = pdf.entries(shadings); i < n; ++i)
            fixedUse(pdf.get(pdf.value(shadings, i), PDF_NAME(ColorSpace)), inside(where, Where::Gradient));

        pdf_obj* patterns = pdf.get(resources, PDF_NAME(Pattern));
        for (int i = 0, n = pdf.entries(patterns); i < n; ++i) {
            pdf_obj* pattern = pdf.value(patterns, i);
            fixedUse(pdf.get(pdf.get(pattern, PDF_NAME(Shading)), PDF_NAME(ColorSpace)), inside(where, Where::Gradient));
            readState(pdf.get(pattern, PDF_NAME(ExtGState)));
            if (pdf.isStream(pattern)) walkStream(pattern, resources, inside(where, Where::Pattern), depth);
        }

        pdf_obj* objects = pdf.get(resources, PDF_NAME(XObject));
        for (int i = 0, n = pdf.entries(objects); i < n; ++i) {
            pdf_obj* object = pdf.value(objects, i);
            if (pdf.name(pdf.get(object, PDF_NAME(Subtype))) == "Image") {
                fixedUse(pdf.get(object, PDF_NAME(ColorSpace)), inside(where, Where::Image));
                pdf_obj* alternates = pdf.get(object, "Alternates");
                for (int j = 0, m = pdf.length(alternates); j < m; ++j)
                    fixedUse(pdf.get(pdf.get(pdf.item(alternates, j), PDF_NAME(Image)), PDF_NAME(ColorSpace)),
                             inside(where, Where::Image));
            } else if (pdf.isStream(object)) {
                walkStream(object, resources, inside(where, Where::Form), depth);
            }
        }

        pdf_obj* states = pdf.get(resources, PDF_NAME(ExtGState));
        for (int i = 0, n = pdf.entries(states); i < n; ++i) {
            readState(pdf.value(states, i));
            pdf_obj* group = pdf.get(pdf.get(pdf.value(states, i), PDF_NAME(SMask)), PDF_NAME(G));
            if (pdf.isStream(group)) walkStream(group, resources, inside(where, Where::SoftMask), depth);
        }

        pdf_obj* fonts = pdf.get(resources, PDF_NAME(Font));
        for (int i = 0, n = pdf.entries(fonts); i < n; ++i) {
            pdf_obj* font = pdf.value(fonts, i);
            pdf_obj* glyphs = pdf.get(font, PDF_NAME(CharProcs));
            if (!pdf.isDict(glyphs)) continue;
            pdf_obj* own = pdf.get(font, PDF_NAME(Resources));
            for (int j = 0, m = pdf.entries(glyphs); j < m; ++j) {
                pdf_obj* glyph = pdf.value(glyphs, j);
                if (pdf.isStream(glyph)) readStream(glyph, glyph, own ? own : resources, inside(where, Where::Type3));
            }
            if (own) walkResources(own, inside(where, Where::Type3), depth + 1);
        }
    }

    void readState(pdf_obj* state) {
        if (withArtwork_ && state) {
            std::string text = "state";
            int budget = 20000;
            for (const char* key : {"BM", "OP", "op", "OPM", "CA", "ca", "AIS", "TK", "LW", "LC", "LJ", "ML", "D", "SA"}) {
                text += std::string("/") + key;
                describe(pdf.get(state, std::string(key)), &text, 0, &budget);
            }
            artwork.insert(std::move(text));
        }
        pdf_obj* halftone = pdf.get(state, "HT");
        if (!pdf.isDict(halftone)) return;
        for (const auto& [source, target] : mapping_)
            if (pdf.get(halftone, source))
                block("halftone:" + source, quoted(source) + " has its own halftone screen on page " + pageText() +
                      ". Removing the ink could change the screening.");
    }

    void walkStream(pdf_obj* stream, pdf_obj* parentResources, Where where, int depth) {
        pdf_obj* own = pdf.get(stream, PDF_NAME(Resources));
        readStream(stream, stream, own ? own : parentResources, where);
        if (own) walkResources(own, where, depth + 1);
    }

    void walkAppearance(pdf_obj* appearance, int depth) {
        if (depth > 3 || !appearance) return;
        if (pdf.isStream(appearance)) {
            walkStream(appearance, nullptr, Where::Annotation, 0);
            return;
        }
        for (int i = 0, n = pdf.entries(appearance); i < n; ++i) walkAppearance(pdf.value(appearance, i), depth + 1);
    }

    /** Reads each stream once for each resource dictionary its names are looked up in. */
    void readStream(pdf_obj* holder, pdf_obj* stream, pdf_obj* resources, Where where) {
        if (!stream) return;
        const void* id = pdf.resolved(holder);
        if (!readStreams_.insert({id, pdf.resolved(resources)}).second) return;
        checkpoint("inspect", cancel_);
        const ContentUse use = readContent(pdf.ctx, doc_, stream, resources);
        if (withArtwork_) artwork.insert(contentWithoutTints(pdf.ctx, doc_, stream, resources));
        pdf_obj* dict = pdf.get(resources, PDF_NAME(ColorSpace));
        const auto lookup = [&](int name) { return spaceFor(pdf.get(dict, use.names[static_cast<size_t>(name)])); };

        Content content;
        content.holder = keeper.keep(holder);
        content.resources = resources ? keeper.keep(resources) : nullptr;
        content.isPage = where == Where::Page;
        content.page = page_;
        content.errors = use.errors;

        struct Channel {
            Space* space = nullptr;
            bool chosen = false;   // this stream set the colour space, so it is not inherited
            bool untinted = false; // selected and not given a tint yet: full tint
        };
        std::array<Channel, 2> now;
        std::vector<std::array<Channel, 2>> saved;
        const bool repeated = contentOf_.count(id) != 0;
        const auto count = [&](const Channel& channel) {
            if (repeated || !channel.space || !channel.space->affected) return;
            if (channel.space->family == Space::Family::Separation) ++plainColours;
            else if (channel.space->family == Space::Family::DeviceN) {
                ++mixedColours;
                if (channel.space->plan.combines) ++combined;
            }
        };
        const auto select = [&](Channel& channel, int name) {
            channel = {lookup(name), true, true};
            Space* space = channel.space;
            if (!space) return;
            space->selected = true;
            if (!space->affected) return;
            if (space->shrinks()) content.shrinking[use.names[static_cast<size_t>(name)]] = space;
            if (where != Where::Page && where != Where::Form) blockUse(*space, where);
            else if (space->family == Space::Family::Indexed) blockUse(*space, Where::Indexed);
            else if (space->family == Space::Family::Pattern) blockUse(*space, Where::Pattern);
        };
        const auto tint = [&](Channel& channel) {
            if (!channel.chosen && where != Where::Page && inheritedTintPage_ < 0) inheritedTintPage_ = page_;
            channel.untinted = false;
            count(channel);
        };
        const auto paint = [&](Channel& channel) {
            if (channel.untinted) count(channel);
            channel.untinted = false;
        };
        for (const Event& event : use.events) switch (event.op) {
            case Op::Save: saved.push_back(now); break;
            case Op::Restore:
                if (!saved.empty()) {
                    now = saved.back();
                    saved.pop_back();
                }
                break;
            case Op::SelectFill: select(now[0], event.name); break;
            case Op::SelectStroke: select(now[1], event.name); break;
            case Op::TintFill: tint(now[0]); break;
            case Op::TintStroke: tint(now[1]); break;
            case Op::DeviceFill: now[0] = {nullptr, true, false}; break;
            case Op::DeviceStroke: now[1] = {nullptr, true, false}; break;
            case Op::PaintFill: paint(now[0]); break;
            case Op::PaintStroke: paint(now[1]); break;
            case Op::PaintBoth: paint(now[0]); paint(now[1]); break;
            case Op::InlineImage:
                if (event.name >= 0)
                    if (const Space* space = lookup(event.name))
                        if (space->affected) blockUse(*space, inside(where, Where::Image));
                break;
        }
        if (use.errors)  // a colour space may be selected where reading stopped
            for (int i = 0, n = pdf.entries(dict); i < n; ++i)
                if (Space* space = spaceFor(pdf.value(dict, i))) space->selected = true;

        const auto first = contentOf_.emplace(id, contents.size());
        if (!first.second) {
            // The same Form without its own resources, under a page that gives its names another meaning.
            if (contents[first.first->second].shrinking != content.shrinking)
                block("shared", "Grouped artwork on page " + pageText() + " takes its colours from more than one page, "
                                "so the inks cannot be merged safely.");
            return;
        }
        contents.push_back(std::move(content));
    }

    void finish() {
        for (const auto& [source, target] : mapping_)
            for (const std::string& ink : {source, target})
                if (!inks.count(ink)) block("missing:" + ink, quoted(ink) + " is not a spot ink in this PDF.");
        for (const auto& [source, target] : mapping_)
            if (inks.count(target) && !definitions.count(target))
                block("undefined:" + target, "This PDF does not say how " + quoted(target) + " looks on its own, so "
                                             "nothing can be merged into it.");
        bool shrinking = false;
        for (const auto& entry : spaces_) {
            const Space& space = *entry.second;
            if (!space.affected || !space.selected) continue;
            shrinking |= space.shrinks();
            if (space.family == Space::Family::DeviceN && space.plan.names.size() > 1) checkMix(space);
        }
        if (shrinking && inheritedTintPage_ >= 0)
            block("inherited", "Grouped artwork on page " + std::to_string(inheritedTintPage_ + 1) +
                  " sets tints for a colour it takes from the page around it. A mixed colour loses an ink in this "
                  "merge, so those tints would no longer fit.");
        for (const auto& content : contents)
            if (!content.shrinking.empty() && content.errors)
                block("damaged", "The content of page " + std::to_string(content.page + 1) +
                      " has errors, so its mixed colours cannot be rewritten safely.");
    }

    void checkMix(const Space& space);
};

/** Specification section 5.4: samples per ink, or 0 when even 3 are too many. */
int gridSize(size_t inkCount) {
    for (int size = 17; size >= 3; size -= 2) {
        size_t bytes = 4;
        for (size_t i = 0; i < inkCount && bytes <= kMaxFunctionBytes; ++i) bytes *= static_cast<size_t>(size);
        if (bytes <= kMaxFunctionBytes) return size;
    }
    return 0;
}

void Inspection::checkMix(const Space& space) {
    std::string list;
    for (const auto& name : space.names) list += (list.empty() ? "" : " + ") + name;
    const std::string where = " (" + list + ", page " + std::to_string(space.page + 1) + ")";
    bool cmyk = pdf.name(pdf.item(space.obj, 2)) == "DeviceCMYK";
    for (const auto& name : space.names) {
        const auto target = mapping_.find(name);
        if (target == mapping_.end() || !definitions.count(target->second)) continue;
        cmyk = cmyk && pdf.name(pdf.item(definitions[target->second], 2)) == "DeviceCMYK";
    }
    if (!cmyk)
        block("alternate:" + list, "A mixed colour" + where + " or its new ink is not defined in CMYK, so its preview "
                                   "colour cannot be calculated.");
    if (!gridSize(space.plan.names.size()))
        block("grid:" + list, "A mixed colour" + where + " has too many inks to calculate a new preview colour.");
}

// ---- rewriting --------------------------------------------------------------------------------------------------

/** Changes the tints of mixed colours that lose an ink. Every other operator passes through unchanged. */
struct TintState {
    const std::map<std::string, const Space*>* shrinking;
    std::array<const Space*, 2> now{};
    std::vector<std::array<const Space*, 2>> saved;
    bool failed = false;

    void select(size_t channel, const char* name) noexcept {
        try {
            const auto found = shrinking->find(name);
            now[channel] = found == shrinking->end() ? nullptr : found->second;
        } catch (...) { failed = true; }
    }
    void save() noexcept {
        try { saved.push_back(now); } catch (...) { failed = true; }
    }
    void restore() noexcept {
        if (saved.empty()) return;
        now = saved.back();
        saved.pop_back();
    }
    int rewrite(size_t channel, int count, const float* in, float* out) noexcept {
        const Space* space = now[channel];
        if (!space) {
            std::copy(in, in + count, out);
            return count;
        }
        try {
            const auto tints = mergeTints(space->plan, in, static_cast<size_t>(count));
            std::copy(tints.begin(), tints.end(), out);
            return static_cast<int>(tints.size());
        } catch (...) {
            failed = true;
            return 0;
        }
    }
};
struct TintFilter {
    pdf_processor super;
    TintState* state;
};
TintState* stateOf(pdf_processor* p) { return reinterpret_cast<TintFilter*>(p)->state; }

pdf_processor* newTintFilter(fz_context* ctx, pdf_processor* chain, TintState* state) {
    auto* filter = newPassThrough<TintFilter>(ctx, chain);
    filter->state = state;
    pdf_processor& p = filter->super;
    p.op_q = [](fz_context* c, pdf_processor* q) { stateOf(q)->save(); q->chain->op_q(c, q->chain); };
    p.op_Q = [](fz_context* c, pdf_processor* q) { stateOf(q)->restore(); q->chain->op_Q(c, q->chain); };
    p.op_cs = [](fz_context* c, pdf_processor* q, const char* n, fz_colorspace* s) {
        stateOf(q)->select(0, n);
        q->chain->op_cs(c, q->chain, n, s);
    };
    p.op_CS = [](fz_context* c, pdf_processor* q, const char* n, fz_colorspace* s) {
        stateOf(q)->select(1, n);
        q->chain->op_CS(c, q->chain, n, s);
    };
    p.op_sc_color = [](fz_context* c, pdf_processor* q, int n, float* color) {
        float out[FZ_MAX_COLORS + 32] = {};
        const int m = stateOf(q)->rewrite(0, n, color, out);
        q->chain->op_sc_color(c, q->chain, m, out);
    };
    p.op_SC_color = [](fz_context* c, pdf_processor* q, int n, float* color) {
        float out[FZ_MAX_COLORS + 32] = {};
        const int m = stateOf(q)->rewrite(1, n, color, out);
        q->chain->op_SC_color(c, q->chain, m, out);
    };
    p.op_g = [](fz_context* c, pdf_processor* q, float g) { stateOf(q)->now[0] = nullptr; q->chain->op_g(c, q->chain, g); };
    p.op_G = [](fz_context* c, pdf_processor* q, float g) { stateOf(q)->now[1] = nullptr; q->chain->op_G(c, q->chain, g); };
    p.op_rg = [](fz_context* c, pdf_processor* q, float r, float g, float b) {
        stateOf(q)->now[0] = nullptr;
        q->chain->op_rg(c, q->chain, r, g, b);
    };
    p.op_RG = [](fz_context* c, pdf_processor* q, float r, float g, float b) {
        stateOf(q)->now[1] = nullptr;
        q->chain->op_RG(c, q->chain, r, g, b);
    };
    p.op_k = [](fz_context* c, pdf_processor* q, float cy, float m, float y, float k) {
        stateOf(q)->now[0] = nullptr;
        q->chain->op_k(c, q->chain, cy, m, y, k);
    };
    p.op_K = [](fz_context* c, pdf_processor* q, float cy, float m, float y, float k) {
        stateOf(q)->now[1] = nullptr;
        q->chain->op_K(c, q->chain, cy, m, y, k);
    };
    return &p;
}

/** Changes the document in memory to what the inspection found. The inspection must have no blockers. */
class Rewriter {
public:
    Rewriter(fz_context* ctx, pdf_document* doc, const InkMap& mapping, Inspection& found, const CancellationToken& cancel)
        : ctx_(ctx), doc_(doc), mapping_(mapping), found_(found), pdf_(found.pdf), cancel_(cancel) {}

    void run() {
        for (auto& entry : found_.occurrences) {
            checkpoint("rewrite", cancel_);
            Space& space = *entry.space;
            const char* key = entry.key.c_str();
            pdf_obj* dict = entry.dict;
            // Nothing selects it, so removing the definition removes nothing but an empty plate.
            if (!space.selected) {
                guarded(ctx_, [&] { pdf_dict_dels(ctx_, dict, key); });
                continue;
            }
            if (!space.replacement)
                space.replacement = space.plan.names.size() == 1 ? target(space.plan.names[0]) : mix(space);
            pdf_obj* replacement = space.replacement;
            guarded(ctx_, [&] { pdf_dict_puts(ctx_, dict, key, replacement); });
        }
        for (pdf_obj* deviceN : found_.attributeOnly) cleanAttributes(pdf_.item(deviceN, 4));
        for (const auto& content : found_.contents)
            if (!content.shrinking.empty()) {
                checkpoint("rewrite", cancel_);
                rewriteTints(content);
            }
    }

private:
    fz_context* ctx_;
    pdf_document* doc_;
    const InkMap& mapping_;
    Inspection& found_;
    const Pdf& pdf_;
    const CancellationToken& cancel_;
    std::map<std::string, pdf_obj*> targets_;

    /** An indirect reference to the target's own Separation space. */
    pdf_obj* target(const std::string& ink) {
        auto& known = targets_[ink];
        if (known) return known;
        pdf_obj* definition = found_.definitions.at(ink);
        pdf_obj* made = nullptr;
        guarded(ctx_, [&] {
            made = pdf_is_indirect(ctx_, definition) ? pdf_keep_obj(ctx_, definition)
                                                     : pdf_add_object(ctx_, doc_, definition);
        });
        return known = found_.keeper.adopt(made);
    }

    /** Evaluates a tint transform with four outputs. */
    struct Transform {
        fz_context* ctx;
        pdf_function* function = nullptr;
        int inputs;
        Transform(fz_context* c, pdf_obj* obj, int in) : ctx(c), inputs(in) {
            guarded(ctx, [&] { function = pdf_load_function(ctx, obj, in, 4); });
        }
        Transform(const Transform&) = delete;
        ~Transform() { pdf_drop_function(ctx, function); }
        std::array<double, 4> operator()(const float* in) const {
            float out[4] = {};
            guarded(ctx, [&] { pdf_eval_function(ctx, function, in, inputs, out, 4); });
            std::array<double, 4> result{};
            for (size_t i = 0; i < 4; ++i) result[i] = std::isfinite(out[i]) ? std::clamp(out[i], 0.f, 1.f) : 0.0;
            return result;
        }
    };

    /** The new preview colour of a mix (specification section 5.4), as samples in PDF order. */
    std::vector<unsigned char> samples(const Space& space, int size) {
        const auto& plan = space.plan;
        const size_t count = plan.names.size();
        const Transform old(ctx_, pdf_.item(space.obj, 3), static_cast<int>(space.names.size()));
        // For every new position that receives merged ink, the target's own CMYK at each sampled tint.
        std::map<size_t, std::vector<std::array<double, 4>>> own;
        for (size_t i = 0; i < space.names.size(); ++i) {
            const auto slot = static_cast<size_t>(plan.slot[i]);
            if (!mapping_.count(space.names[i]) || own.count(slot)) continue;
            const Transform single(ctx_, pdf_.item(found_.definitions.at(plan.names[slot]), 3), 1);
            for (int s = 0; s < size; ++s) {
                const float tint = static_cast<float>(s) / static_cast<float>(size - 1);
                own[slot].push_back(single(&tint));
            }
        }
        std::vector<int> at(count, 0);
        std::vector<float> in(space.names.size());
        std::vector<unsigned char> out;
        size_t points = 1;
        for (size_t i = 0; i < count; ++i) points *= static_cast<size_t>(size);
        out.reserve(points * 4);
        for (size_t point = 0; point < points; ++point) {
            if (point % 4096 == 0) checkpoint("rewrite", cancel_);
            for (size_t i = 0; i < in.size(); ++i) {
                const auto slot = static_cast<size_t>(plan.slot[i]);
                in[i] = own.count(slot) ? 0.f : static_cast<float>(at[slot]) / static_cast<float>(size - 1);
            }
            auto cmyk = old(in.data());
            for (const auto& [slot, colours] : own)
                for (size_t c = 0; c < 4; ++c)
                    cmyk[c] = combineTints(cmyk[c], colours[static_cast<size_t>(at[slot])][c]);
            for (const double value : cmyk)
                out.push_back(static_cast<unsigned char>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0)));
            for (size_t i = 0; i < count && ++at[i] == size; ++i) at[i] = 0;  // the first ink varies fastest
        }
        return out;
    }

    pdf_obj* mix(const Space& space) {
        const int count = static_cast<int>(space.plan.names.size());
        const int size = gridSize(space.plan.names.size());
        const auto data = samples(space, size);
        const unsigned char* bytes = data.data();
        const size_t length = data.size();
        pdf_obj* attributes = nullptr;
        pdf_obj* old = pdf_.item(space.obj, 4);
        const bool hasOld = pdf_.isDict(old);
        guarded(ctx_, [&] { attributes = hasOld ? pdf_copy_dict(ctx_, old) : pdf_new_dict(ctx_, doc_, 1); });
        found_.keeper.adopt(attributes);
        cleanAttributes(attributes, true);
        pdf_obj* colorants = pdf_.get(attributes, PDF_NAME(Colorants));
        guarded(ctx_, [&] { if (!colorants) colorants = pdf_dict_put_dict(ctx_, attributes, PDF_NAME(Colorants), 2); });
        for (const auto& name : space.names) {
            const auto merged = mapping_.find(name);
            if (merged == mapping_.end()) continue;
            const char* key = merged->second.c_str();
            pdf_obj* definition = target(merged->second);
            guarded(ctx_, [&] { pdf_dict_puts(ctx_, colorants, key, definition); });
        }

        std::vector<const char*> names;
        for (const auto& name : space.plan.names) names.push_back(name.c_str());
        const char* const* text = names.data();
        fz_buffer* buffer = nullptr;
        pdf_obj *dict = nullptr, *function = nullptr, *array = nullptr, *made = nullptr;
        fz_var(buffer); fz_var(dict); fz_var(function); fz_var(array);
        guarded(ctx_, [&] {
            fz_try(ctx_) {
                dict = pdf_new_dict(ctx_, doc_, 8);
                pdf_dict_put_int(ctx_, dict, PDF_NAME(FunctionType), 0);
                pdf_obj* domain = pdf_dict_put_array(ctx_, dict, PDF_NAME(Domain), count * 2);
                pdf_obj* sizes = pdf_dict_put_array(ctx_, dict, PDF_NAME(Size), count);
                for (int i = 0; i < count; ++i) {
                    pdf_array_push_int(ctx_, domain, 0);
                    pdf_array_push_int(ctx_, domain, 1);
                    pdf_array_push_int(ctx_, sizes, size);
                }
                pdf_obj* range = pdf_dict_put_array(ctx_, dict, PDF_NAME(Range), 8);
                for (int i = 0; i < 4; ++i) {
                    pdf_array_push_int(ctx_, range, 0);
                    pdf_array_push_int(ctx_, range, 1);
                }
                pdf_dict_put_int(ctx_, dict, PDF_NAME(BitsPerSample), 8);
                buffer = fz_new_buffer_from_copied_data(ctx_, bytes, length);
                function = addCompressed(ctx_, doc_, buffer, dict);
                array = pdf_new_array(ctx_, doc_, 5);
                pdf_array_push(ctx_, array, PDF_NAME(DeviceN));
                pdf_obj* inks = pdf_array_push_array(ctx_, array, count);
                for (int i = 0; i < count; ++i) pdf_array_push_name(ctx_, inks, text[i]);
                pdf_array_push(ctx_, array, PDF_NAME(DeviceCMYK));
                pdf_array_push(ctx_, array, function);
                pdf_array_push(ctx_, array, attributes);
                made = pdf_add_object(ctx_, doc_, array);
            }
            fz_always(ctx_) {
                fz_drop_buffer(ctx_, buffer);
                pdf_drop_obj(ctx_, dict);
                pdf_drop_obj(ctx_, function);
                pdf_drop_obj(ctx_, array);
            }
            fz_catch(ctx_) { fz_rethrow(ctx_); }
        });
        return found_.keeper.adopt(made);
    }

    /** A new stream object holding `data`, deflated. No C++ objects: called where MuPDF may jump out. */
    static pdf_obj* addCompressed(fz_context* ctx, pdf_document* doc, fz_buffer* data, pdf_obj* dict) {
        fz_buffer* packed = nullptr;
        unsigned char* bytes = nullptr;
        pdf_obj* made = nullptr;
        fz_var(packed); fz_var(bytes);
        fz_try(ctx) {
            size_t size = 0;
            bytes = fz_new_deflated_data_from_buffer(ctx, &size, data, FZ_DEFLATE_DEFAULT);
            packed = fz_new_buffer_from_data(ctx, bytes, size);
            bytes = nullptr;
            pdf_dict_put(ctx, dict, PDF_NAME(Filter), PDF_NAME(FlateDecode));
            made = pdf_add_stream(ctx, doc, packed, dict, 1);
        }
        fz_always(ctx) {
            fz_free(ctx, bytes);
            fz_drop_buffer(ctx, packed);
        }
        fz_catch(ctx) { fz_rethrow(ctx); }
        return made;
    }

    /** Removes the merged inks from a DeviceN attributes dictionary. With `copy`, shared tables are copied first. */
    void cleanAttributes(pdf_obj* attributes, bool copy = false) {
        const auto table = [&](pdf_obj* owner, const char* key) -> pdf_obj* {
            pdf_obj* found = pdf_.get(owner, std::string(key));
            if (!found || !copy) return found;
            guarded(ctx_, [&] {
                pdf_dict_puts_drop(ctx_, owner, key, pdf_is_array(ctx_, found) ? pdf_copy_array(ctx_, found)
                                                                               : pdf_copy_dict(ctx_, found));
                found = pdf_dict_gets(ctx_, owner, key);
            });
            return found;
        };
        pdf_obj* colorants = table(attributes, "Colorants");
        pdf_obj* hints = table(attributes, "MixingHints");
        std::vector<pdf_obj*> dicts = {colorants};
        pdf_obj* order = nullptr;
        if (hints) {
            dicts.push_back(table(hints, "Solidities"));
            dicts.push_back(table(hints, "DotGain"));
            order = table(hints, "PrintingOrder");
        }
        for (pdf_obj* dict : dicts)
            for (const auto& [source, target] : mapping_) {
                const char* key = source.c_str();
                if (pdf_.isDict(dict)) guarded(ctx_, [&] { pdf_dict_dels(ctx_, dict, key); });
            }
        for (int i = pdf_.length(order) - 1; i >= 0; --i)
            if (mapping_.count(pdf_.name(pdf_.item(order, i)))) guarded(ctx_, [&] { pdf_array_delete(ctx_, order, i); });
    }

    void rewriteTints(const Inspection::Content& content) {
        TintState state;
        state.shrinking = &content.shrinking;
        TintState* shared = &state;
        pdf_obj* holder = content.holder;
        pdf_obj* resources = content.resources;
        const bool isPage = content.isPage;
        fz_cookie cookie = {};
        fz_buffer* buffer = nullptr;
        pdf_processor *writer = nullptr, *filter = nullptr;
        pdf_obj *dict = nullptr, *made = nullptr;
        fz_var(buffer); fz_var(writer); fz_var(filter); fz_var(dict); fz_var(made);
        guarded(ctx_, [&] {
            fz_try(ctx_) {
                buffer = fz_new_buffer(ctx_, 4096);
                writer = pdf_new_buffer_processor(ctx_, buffer, 0, 1);
                filter = newTintFilter(ctx_, writer, shared);
                pdf_process_contents(ctx_, filter, doc_, resources,
                                     isPage ? pdf_dict_get(ctx_, holder, PDF_NAME(Contents)) : holder, &cookie, nullptr);
                pdf_close_processor(ctx_, filter);
                if (isPage) {
                    // Always a new stream: the old one may be an array, or shared with another page.
                    dict = pdf_new_dict(ctx_, doc_, 2);
                    made = addCompressed(ctx_, doc_, buffer, dict);
                    pdf_dict_put(ctx_, holder, PDF_NAME(Contents), made);
                } else {
                    pdf_update_stream(ctx_, doc_, holder, buffer, 0);
                }
            }
            fz_always(ctx_) {
                pdf_drop_processor(ctx_, filter);
                pdf_drop_processor(ctx_, writer);
                fz_drop_buffer(ctx_, buffer);
                pdf_drop_obj(ctx_, dict);
                pdf_drop_obj(ctx_, made);
            }
            fz_catch(ctx_) { fz_rethrow(ctx_); }
        });
        if (state.failed) throw MergeFailure("Not enough memory to rewrite the page content.");
        if (cookie.errors) throw MergeFailure("The content of page " + std::to_string(content.page + 1) +
                                              " has errors, so its mixed colours cannot be rewritten safely.");
    }
};

// ---- checking the result ----------------------------------------------------------------------------------------

/** One page of one document, ready to be rendered in bands with every spot ink on its own plate. */
class PlateRenderer {
public:
    PlateRenderer(fz_context* ctx, pdf_document* doc, int index, const std::map<std::string, InkSource>& inks,
                  double dpi)
        : ctx_(ctx) {
        try {
            open(doc, index, inks, dpi);
        } catch (...) {
            close();
            throw;
        }
    }
    PlateRenderer(const PlateRenderer&) = delete;
    PlateRenderer& operator=(const PlateRenderer&) = delete;
    ~PlateRenderer() { close(); }

    int width = 0, height = 0;
    float widthPt = 0.f, heightPt = 0.f;
    double scale = 1.0;
    size_t planes() const { return 4 + names_.size(); }

    PageSeparation band(int y0, int y1) const {
        fz_pixmap* pix = nullptr;
        fz_device* dev = nullptr;
        const fz_irect box = {0, y0, width, y1};
        int components = 0, stride = 0;
        const unsigned char* samples = nullptr;
        fz_var(pix); fz_var(dev);
        guarded(ctx_, [&] {
            fz_try(ctx_) {
                // On a soft edge each plate holds part of the pixel, and the merge formula does not describe that.
                fz_set_aa_level(ctx_, 0);
                pix = fz_new_pixmap_with_bbox(ctx_, colorspace_, box, seps_, 0);
                fz_clear_pixmap(ctx_, pix);
                dev = fz_new_draw_device(ctx_, fz_identity, pix);
                fz_run_display_list(ctx_, list_, dev, matrix_, fz_rect_from_irect(box), nullptr);
                fz_close_device(ctx_, dev);
                components = fz_pixmap_components(ctx_, pix);
                stride = fz_pixmap_stride(ctx_, pix);
                samples = fz_pixmap_samples(ctx_, pix);
            }
            fz_always(ctx_) { fz_drop_device(ctx_, dev); }
            fz_catch(ctx_) {
                fz_drop_pixmap(ctx_, pix);
                fz_rethrow(ctx_);
            }
        });
        const std::unique_ptr<fz_pixmap, std::function<void(fz_pixmap*)>> owner(
            pix, [this](fz_pixmap* p) { fz_drop_pixmap(ctx_, p); });
        if (components != static_cast<int>(planes())) throw MergeFailure("Unexpected plate layout.");
        PageSeparation out;
        out.widthPx = width;
        out.heightPx = y1 - y0;
        const size_t rows = static_cast<size_t>(y1 - y0), columns = static_cast<size_t>(width);
        static const char* const process[] = {"Cyan", "Magenta", "Yellow", "Black"};
        for (size_t c = 0; c < planes(); ++c) {
            InkPlane plane;
            plane.kind = c < 4 ? static_cast<InkKind>(c) : kInkSpot;
            plane.name = c < 4 ? process[c] : names_[c - 4];
            plane.pixels.resize(rows * columns);
            for (size_t y = 0; y < rows; ++y) {
                const unsigned char* row = samples + y * static_cast<size_t>(stride) + c;
                for (size_t x = 0; x < columns; ++x) plane.pixels[y * columns + x] = row[x * planes()];
            }
            out.planes.push_back(std::move(plane));
        }
        return out;
    }

private:
    fz_context* ctx_;
    fz_colorspace* colorspace_ = nullptr;  // borrowed
    fz_page* page_ = nullptr;
    fz_separations* seps_ = nullptr;
    fz_display_list* list_ = nullptr;
    fz_matrix matrix_ = fz_identity;
    std::vector<std::string> names_;

    void close() {
        fz_drop_display_list(ctx_, list_);
        fz_drop_separations(ctx_, seps_);
        fz_drop_page(ctx_, page_);
    }

    void open(pdf_document* doc, int index, const std::map<std::string, InkSource>& inks, double dpi) {
        fz_rect bounds = fz_empty_rect;
        fz_device* dev = nullptr;
        fz_var(dev);
        guarded(ctx_, [&] {
            colorspace_ = fz_document_output_intent(ctx_, &doc->super);
            if (!colorspace_ || fz_colorspace_type(ctx_, colorspace_) != FZ_COLORSPACE_CMYK ||
                fz_colorspace_n(ctx_, colorspace_) != 4)
                colorspace_ = fz_device_cmyk(ctx_);
            page_ = fz_load_page(ctx_, &doc->super, index);
            bounds = fz_bound_page(ctx_, page_);
            // Not fz_page_separations: it misses inks that only nested artwork declares, and those would then
            // appear on the process plates in one of the two renders.
            seps_ = fz_new_separations(ctx_, 0);
        });
        for (const auto& [name, source] : inks) {
            const char* text = name.c_str();
            const InkSource from = source;
            fz_colorspace* space = nullptr;
            fz_var(space);
            guarded(ctx_, [&] {
                fz_try(ctx_) {
                    space = pdf_load_colorspace(ctx_, from.space);
                    fz_add_separation(ctx_, seps_, text, space, from.channel);
                    fz_set_separation_behavior(ctx_, seps_, fz_count_separations(ctx_, seps_) - 1, FZ_SEPARATION_SPOT);
                }
                fz_always(ctx_) { fz_drop_colorspace(ctx_, space); }
                fz_catch(ctx_) { fz_rethrow(ctx_); }
            });
            names_.push_back(name);
        }
        widthPt = bounds.x1 - bounds.x0;
        heightPt = bounds.y1 - bounds.y0;
        if (!std::isfinite(widthPt) || !std::isfinite(heightPt) || widthPt <= 0.f || heightPt <= 0.f)
            throw MergeFailure("Page " + std::to_string(index + 1) + " has no usable size.");
        scale = std::min(dpi / 72.0, std::sqrt(kMaxVerifyPixels / (static_cast<double>(widthPt) * heightPt)));
        width = std::max(1, static_cast<int>(std::lround(widthPt * scale)));
        height = std::max(1, static_cast<int>(std::lround(heightPt * scale)));
        matrix_ = fz_concat(fz_translate(-bounds.x0, -bounds.y0),
                            fz_scale(static_cast<float>(scale), static_cast<float>(scale)));
        guarded(ctx_, [&] {
            fz_try(ctx_) {
                list_ = fz_new_display_list(ctx_, bounds);
                dev = fz_new_list_device(ctx_, list_);
                pdf_run_page_with_usage(ctx_, pdf_page_from_fz_page(ctx_, page_), dev, fz_identity, "Print", nullptr);
                fz_close_device(ctx_, dev);
            }
            fz_always(ctx_) { fz_drop_device(ctx_, dev); }
            fz_catch(ctx_) { fz_rethrow(ctx_); }
        });
    }
};

/** Owns the MuPDF context and the documents opened in it. */
class Session {
public:
    Session() : ctx(newMupdfContext(FZ_STORE_DEFAULT)) {
        if (!ctx) throw MergeFailure("Cannot create the MuPDF context.");
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    ~Session() {
        for (pdf_document* doc : docs_) fz_drop_document(ctx, &doc->super);
        fz_drop_context(ctx);
    }
    pdf_document* open(const std::string& path) {
        const char* text = path.c_str();
        return own([&] { return pdf_open_document(ctx, text); });
    }
    pdf_document* open(fz_buffer* data) {
        return own([&] {
            fz_stream* stream = nullptr;
            pdf_document* doc = nullptr;
            fz_var(stream);
            fz_try(ctx) {
                stream = fz_open_buffer(ctx, data);
                doc = pdf_open_document_with_stream(ctx, stream);
            }
            fz_always(ctx) { fz_drop_stream(ctx, stream); }
            fz_catch(ctx) { fz_rethrow(ctx); }
            return doc;
        });
    }
    fz_context* const ctx;

private:
    std::vector<pdf_document*> docs_;

    template <class F>
    pdf_document* own(F openDocument) {
        docs_.reserve(docs_.size() + 1);
        pdf_document* doc = nullptr;
        int locked = 0;
        guarded(ctx, [&] { doc = openDocument(); });
        docs_.push_back(doc);
        guarded(ctx, [&] { locked = pdf_needs_password(ctx, doc); });
        if (locked) throw MergeFailure("Document is encrypted and requires a password.");
        return doc;
    }
};

bool sameBoxes(const Pdf& pdf, pdf_document* before, pdf_document* after, int index) {
    bool same = true;
    fz_context* ctx = pdf.ctx;
    guarded(ctx, [&] {
        pdf_obj* a = pdf_lookup_page_obj(ctx, before, index);
        pdf_obj* b = pdf_lookup_page_obj(ctx, after, index);
        pdf_obj* const boxes[] = {PDF_NAME(MediaBox), PDF_NAME(CropBox), PDF_NAME(TrimBox), PDF_NAME(BleedBox),
                                  PDF_NAME(ArtBox)};
        for (pdf_obj* box : boxes) {
            const fz_rect x = pdf_to_rect(ctx, pdf_dict_get_inheritable(ctx, a, box));
            const fz_rect y = pdf_to_rect(ctx, pdf_dict_get_inheritable(ctx, b, box));
            same = same && x.x0 == y.x0 && x.y0 == y.y0 && x.x1 == y.x1 && x.y1 == y.y1;
        }
        same = same && pdf_dict_get_inheritable_int(ctx, a, PDF_NAME(Rotate)) ==
                           pdf_dict_get_inheritable_int(ctx, b, PDF_NAME(Rotate));
        same = same && pdf_dict_get_real_default(ctx, a, PDF_NAME(UserUnit), 1.f) ==
                           pdf_dict_get_real_default(ctx, b, PDF_NAME(UserUnit), 1.f);
    });
    return same;
}

/** Specification section 7 on every page. Adds a refusal for each page that would print differently. */
void compareDocuments(fz_context* ctx, pdf_document* before, const Inspection& old, pdf_document* after,
                      const Inspection& now, const InkMap& mapping, const CancellationToken& cancel,
                      std::vector<std::string>* blockers) {
    if (old.pages != now.pages) throw MergeFailure("The result has a different number of pages.");
    if (old.artwork != now.artwork) throw MergeFailure("The merge changed more than colours.");
    // Resources, not plates: a definition nothing paints with would still make an empty plate.
    for (const auto& [source, target] : mapping)
        if (now.inks.count(source) || !now.attributeOnly.empty())
            throw MergeFailure(quoted(source) + " is still in the result.");
    size_t listed = 0;
    for (int page = 0; page < old.pages; ++page) {
        checkpoint("compare", cancel);
        const std::string label = "Page " + std::to_string(page + 1);
        if (!sameBoxes(old.pdf, before, after, page)) throw MergeFailure(label + " has different page boxes in the result.");
        const auto& inks = old.pageInks[static_cast<size_t>(page)];
        const bool merged = std::any_of(mapping.begin(), mapping.end(),
                                        [&inks](const auto& item) { return inks.count(item.first) != 0; });
        const double dpi = merged ? kVerifyDpi : kUntouchedDpi;
        const PlateRenderer a(ctx, before, page, inks, dpi);
        const PlateRenderer b(ctx, after, page, now.pageInks[static_cast<size_t>(page)], dpi);
        if (a.width != b.width || a.height != b.height) throw MergeFailure(label + " has a different size in the result.");
        const size_t row = static_cast<size_t>(a.width) * std::max(a.planes(), b.planes());
        const int rows = static_cast<int>(std::clamp<size_t>(kMaxBandBytes / row, 1, static_cast<size_t>(a.height)));
        for (int y = 0; y < a.height; y += rows) {
            checkpoint("compare", cancel);
            const int end = std::min(a.height, y + rows);
            const auto found = compareMergedPlates(a.band(y, end), b.band(y, end), mapping);
            if (found.kind == MergedPlateDifference::Kind::None) continue;
            char place[96];
            const double mm = 25.4 / 72.0 / a.scale;
            std::snprintf(place, sizeof(place), ", %.1f mm from the left and %.1f mm from the top: ",
                          (found.x + 0.5) * mm, (found.y + y + 0.5) * mm);
            if (found.kind == MergedPlateDifference::Kind::TargetPlate)
                blockers->push_back(label + place + found.source + " overlaps " + found.plate +
                                    " here. Merging them would change the printed result.");
            else
                blockers->push_back(label + place + "the " + found.plate + " plate would change. " + found.note);
            ++listed;
            break;
        }
        if (listed == kMaxListedPages && page + 1 < old.pages) {
            blockers->push_back("Later pages were not checked.");
            return;
        }
    }
}

ObjColor mergedColour(const ObjColor& was, const InkMap& mapping) {
    ObjColor out = was;
    if (was.kind != ColorSpaceKind::Separation && was.kind != ColorSpaceKind::DeviceN) return out;
    const InkPlan plan = planInks(was.colorants, mapping);
    out.colorants = plan.names;
    out.comps = mergeTints(plan, was.comps.data(), was.comps.size());
    return out;
}

/** Every painted object is still there, in place, with the colour the request asks for. */
void compareObjects(const std::string& input, const std::string& output, const InkMap& mapping,
                    const CancellationToken& cancel) {
    PdfSeparationEngine before, after;
    std::string error;
    if (!before.loadDocument(input, &error) || !after.loadDocument(output, &error)) throw MergeFailure(error);
    if (before.pageCount() != after.pageCount()) throw MergeFailure("The result has a different number of pages.");
    const auto colour = [&mapping](const ObjColor& was, const ObjColor& now) {
        if (was.present != now.present) return false;
        if (!was.present) return true;
        const ObjColor expected = mergedColour(was, mapping);
        if (expected.colorants != now.colorants || expected.comps.size() != now.comps.size()) return false;
        // A mix that is down to one ink is a plain spot colour now.
        if (was.kind != now.kind && !(was.kind == ColorSpaceKind::DeviceN && now.kind == ColorSpaceKind::Separation))
            return false;
        for (size_t i = 0; i < expected.comps.size(); ++i)
            if (std::fabs(expected.comps[i] - now.comps[i]) > 1e-4f) return false;
        return true;
    };
    const auto near = [](float a, float b) { return std::fabs(a - b) <= 0.01f; };
    const auto samePath = [&near](const PageObject& a, const PageObject& b) {
        return std::equal(a.polys.begin(), a.polys.end(), b.polys.begin(), b.polys.end(),
                          [&near](const PolyLine& x, const PolyLine& y) {
                              return x.closed == y.closed &&
                                     std::equal(x.pts.begin(), x.pts.end(), y.pts.begin(), y.pts.end(),
                                                [&near](const PointF& p, const PointF& q) {
                                                    return near(p.x, q.x) && near(p.y, q.y);
                                                });
                          });
    };
    const auto same = [&](const std::vector<PageObject>& a, const std::vector<PageObject>& b) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](const PageObject& x, const PageObject& y) {
            return x.kind == y.kind && colour(x.fill, y.fill) && colour(x.stroke, y.stroke) &&
                   x.fillOverprint == y.fillOverprint && x.strokeOverprint == y.strokeOverprint && x.opm == y.opm &&
                   std::fabs(x.alpha - y.alpha) <= 1e-4f && near(x.strokeWidthPt, y.strokeWidthPt) &&
                   x.evenOdd == y.evenOdd && samePath(x, y) && near(x.fontSizePt, y.fontSizePt) && near(x.x0, y.x0) && near(x.y0, y.y0) && near(x.x1, y.x1) &&
                   near(x.y1, y.y1);
        });
    };
    for (int page = 0; page < before.pageCount(); ++page) {
        checkpoint("objects", cancel);
        PageObjects a, b;
        if (!before.scanObjects(page, &a, &error) || !after.scanObjects(page, &b, &error)) throw MergeFailure(error);
        const std::string label = "Page " + std::to_string(page + 1);
        if (a.truncated || b.truncated) throw MergeFailure(label + " has too many objects to check the result.");
        if (!same(a.objects, b.objects) || !same(a.patternArtwork, b.patternArtwork))
            throw MergeFailure(label + ": the artwork in the result does not match the original.");
    }
}

void fillReport(const Inspection& found, InkMergeReport* report) {
    report->plainColours = found.plainColours;
    report->mixedColours = found.mixedColours;
    report->combined = found.combined;
    report->blockers.insert(report->blockers.end(), found.blockers.begin(), found.blockers.end());
}

void noteLayers(fz_context* ctx, pdf_document* doc, InkMergeReport* report) {
    bool hidden = false;
    guarded(ctx, [&] {
        for (int i = 0, n = pdf_count_layers(ctx, doc); i < n; ++i) hidden |= !pdf_layer_is_enabled(ctx, doc, i);
    });
    if (hidden)
        report->warnings.push_back("Some layers are switched off. Their inks are merged too, but overlaps were only "
                                   "checked in the layers that are on.");
}

void save(fz_context* ctx, pdf_document* doc, const char* path, fz_buffer** memory) {
    fz_output* out = nullptr;
    fz_var(out);
    guarded(ctx, [&] {
        fz_try(ctx) {
            pdf_write_options options = pdf_default_write_options;
            options.do_garbage = 1;  // the old definitions are not referenced any more
            if (path) {
                pdf_save_document(ctx, doc, path, &options);
            } else {
                *memory = fz_new_buffer(ctx, 1 << 16);
                out = fz_new_output_with_buffer(ctx, *memory);
                pdf_write_document(ctx, doc, out, &options);
                fz_close_output(ctx, out);
            }
        }
        fz_always(ctx) { fz_drop_output(ctx, out); }
        fz_catch(ctx) { fz_rethrow(ctx); }
    });
}

/** Opens, inspects and changes `input`, then writes it to `path` or to `memory`. False when refused. */
bool mergeInto(Session& session, const std::string& input, const InkMap& mapping, const CancellationToken& cancel,
               const char* path, fz_buffer** memory, InkMergeReport* report) {
    checkpoint("open", cancel);
    pdf_document* doc = session.open(input);
    Inspection found(session.ctx, doc, mapping, cancel);
    found.run();
    fillReport(found, report);
    if (!report->blockers.empty()) return false;
    Rewriter(session.ctx, doc, mapping, found, cancel).run();
    checkpoint("write", cancel);
    save(session.ctx, doc, path, memory);
    return true;
}

/** Compares a finished merge with the original, both freshly opened. */
void check(Session& session, const std::string& input, pdf_document* after, const InkMap& mapping,
           const CancellationToken& cancel, InkMergeReport* report) {
    pdf_document* before = session.open(input);
    noteLayers(session.ctx, before, report);
    Inspection old(session.ctx, before, mapping, cancel, true);
    old.run();
    Inspection now(session.ctx, after, mapping, cancel, true);
    now.run();
    compareDocuments(session.ctx, before, old, after, now, mapping, cancel, &report->blockers);
}

const char* const kCancelled = "Merging the inks was cancelled.";

/** Runs `work` and turns every failure into a message. */
template <class F>
bool reported(std::string* error, F work) {
    std::string message;
    try {
        if (work()) {
            if (error) error->clear();
            return true;
        }
        return false;
    } catch (const Cancelled&) {
        message = kCancelled;
    } catch (const MergeFailure& failure) {
        message = std::string("The inks could not be merged. ") + failure.what();
    } catch (const std::bad_alloc&) {
        message = "There is not enough memory to merge the inks.";
    } catch (const std::exception& failure) {
        message = std::string("The inks could not be merged. ") + failure.what();
    }
    if (error) *error = message;
    return false;
}

std::string joined(const std::vector<std::string>& lines) {
    std::string out;
    for (const auto& line : lines) out += (out.empty() ? "" : "\n") + line;
    return out;
}

}  // namespace

bool previewInkMerge(const std::string& input, const InkMergeRequest& request, InkMergeReport* report,
                     std::string* error, const CancellationToken& cancel) {
    if (!report) {
        if (error) *error = "Missing result report.";
        return false;
    }
    *report = {};
    InkMergeReport result;
    const bool ok = reported(error, [&] {
        checkRequest(request, &result.blockers);
        if (!result.blockers.empty()) return true;
        const InkMap& mapping = request.sourceToTarget;
        Session session;
        fz_buffer* memory = nullptr;
        const std::unique_ptr<fz_buffer*, std::function<void(fz_buffer**)>> owner(
            &memory, [&session](fz_buffer** buffer) { fz_drop_buffer(session.ctx, *buffer); });
        if (!mergeInto(session, input, mapping, cancel, nullptr, &memory, &result)) return true;
        check(session, input, session.open(memory), mapping, cancel, &result);
        return true;
    });
    if (ok) *report = std::move(result);
    return ok;
}

bool applyInkMerge(const std::string& input, const std::string& output, const InkMergeRequest& request,
                   const CancellationToken& cancel, const std::shared_ptr<pexport::IFileOps>& ops,
                   const pexport::FileStat* expectedSource, InkMergeReport* report,
                   PdfPublishResult* publishResult, std::string* error) {
    if (publishResult) *publishResult = {};
    if (report) *report = {};
    InkMergeReport result;
    checkRequest(request, &result.blockers);
    if (!result.blockers.empty()) {
        const std::string message = joined(result.blockers);
        if (publishResult) {
            publishResult->status = PdfPublishStatus::InvalidInput;
            publishResult->error = message;
        }
        if (error) *error = message;
        if (report) *report = std::move(result);
        return false;
    }
    const InkMap& mapping = request.sourceToTarget;
    const auto generate = [&](const std::string& staged, std::string* problem) {
        const bool ok = reported(problem, [&] {
            Session session;
            return mergeInto(session, input, mapping, cancel, staged.c_str(), nullptr, &result);
        });
        if (!result.blockers.empty() && problem) *problem = joined(result.blockers);
        return ok;
    };
    const auto verify = [&](const std::string& staged, std::string* problem) {
        const bool ok = reported(problem, [&] {
            Session session;
            check(session, input, session.open(staged), mapping, cancel, &result);
            if (!result.blockers.empty()) return false;
            compareObjects(input, staged, mapping, cancel);
            return true;
        });
        if (!result.blockers.empty() && problem) *problem = joined(result.blockers);
        return ok;
    };
    const bool ok = publishVerifiedPdf(input, output, "ink-merge", expectedSource, cancel, ops, generate, verify,
                                       publishResult, error);
    if (report) *report = std::move(result);
    return ok;
}

#endif

}  // namespace pdffix
