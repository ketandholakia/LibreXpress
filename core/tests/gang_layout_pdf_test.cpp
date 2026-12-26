// The PDF tests of docs/prepress/GANG_LAYOUT_SPEC.md. Without an argument every part runs; with one, only that part.
#include "GangLayout.h"
#include "step_repeat_test_support.h"

#include <functional>

namespace {

const std::string kBoxes = "/MediaBox [0 0 200 200]";

/** Three labels of different sizes, each with a spot ink of its own or with process colours. */
struct Job {
    std::string red, blue, black;
    Job()
        : red(pdf(kSheet + kLabel)),
          blue(pdf("/B cs 1 scn 20 100 60 40 re f 0 0 0 1 k 30 110 10 20 re f 0 0 0 1 k BT /F 7 Tf 45 120 Td (Blue) Tj ET")),
          black(pdf("0 .6 1 0 k 20 100 80 70 re f 1 0 0 0 k 30 110 20 20 re f")) {}
};
GangLabel labelOf(const std::string& path, double x0, double y0, double x1, double y1, long long quantity) {
    GangLabel out;
    out.source.path = path;
    const double r[4] = {x0, y0, x1, y1};
    std::copy(r, r + 4, out.source.labelPt);
    out.quantity = quantity;
    return out;
}
GangOptions job(const Job& files, GangCutting cutting, double width = 420, double height = 300) {
    GangOptions o;
    o.cutting = cutting;
    o.roll = cutting != GangCutting::Guillotine;
    o.labels = {labelOf("", 20, 30, 120, 90, 600), labelOf(files.blue, 20, 60, 80, 100, 900),
                labelOf(files.black, 20, 30, 100, 100, 250)};
    o.media = {{width, height}};
    o.gapAcrossPt = o.gapAroundPt = 10;
    o.sideMarginPt = 30;
    o.bleedPt = 4;
    if (cutting == GangCutting::Guillotine) {
        o.endMarginPt = 30;
        o.gripperPt = 20;
        o.cropMarks.offsetPt = 6;
        o.cropMarks.lengthPt = 14;
    }
    return o;
}
std::string made(const std::string& input, const GangOptions& o, int line) {
    const auto before = read(input), output = newPath();
    std::string error;
    PdfPublishResult result;
    const bool ok = writeGangLayout(input, output, o, nullptr, {}, {}, &result, &error);
    CHECK(read(input) == before);
    CHECK(ok == fs::exists(fs::u8path(output)) && ok == result.committed);
    if (!ok) failed(line, error);
    return ok ? output : std::string();
}
std::string gangRefused(const std::string& input, const GangOptions& o, const std::string& output = newPath()) {
    const bool existed = fs::exists(fs::u8path(output));
    std::string error;
    PdfPublishResult result;
    CHECK(!writeGangLayout(input, output, o, nullptr, {}, {}, &result, &error));
    CHECK(!result.committed && fs::exists(fs::u8path(output)) == existed && !error.empty());
    return error;
}

void artwork() {
    test = "GL-20";
    const Job files;
    for (const GangCutting cutting : {GangCutting::Lanes, GangCutting::Guillotine, GangCutting::Free}) {
        auto o = job(files, cutting);
        o.labels[0].mayTurn = o.labels[1].mayTurn = true;
        o.labels[2].rotation = 270;
        const auto plain = made(files.red, o, __LINE__);
        if (plain.empty()) continue;
        std::string error;
        CHECK(checkGangLayout(files.red, plain, o, {}, {}, &error));
        test = "GL-21";
        o.marks.inks = {{kInkBlack, "", {}}};
        o.marks.registerMarks = o.marks.inkNames = o.marks.patches = true;
        o.marks.registerSizePt = 8;
        o.marks.letterHeightPt = 6;
        o.marks.patchSizePt = 8;
        made(files.red, o, __LINE__);
        test = "GL-20";
    }
    test = "GL-22";  // crop marks exist and print
    auto o = job(files, GangCutting::Guillotine);
    GangPlan plan;
    std::string error;
    CHECK(planGangLayout(o, {}, &plan, &error) && !plan.cutMarks.empty());
    o.cropMarks.on = false;
    CHECK(planGangLayout(o, {}, &plan, &error) && plan.cutMarks.empty());
}

void distortion() {
    test = "GL-23";
    const Job files;
    auto o = job(files, GangCutting::Lanes);
    o.heightFactor = 0.95;
    const auto out = made(files.red, o, __LINE__);
    if (out.empty()) return;
    CHECK(recordedHeightFactor(out, 0) < 0.951);
    test = "GL-24";  // a layout is not a label any more
    auto again = job(files, GangCutting::Lanes, 900, 600);
    again.labels = {labelOf("", 0, 0, 200, 100, 10)};
    CHECK(contains(gangRefused(out, again), "distorted"));
}

void safety() {
    test = "GL-25";
    const Job files;
    const auto with = [&](const std::string& second) {
        auto o = job(files, GangCutting::Lanes);
        o.labels[1].source.path = second;
        return o;
    };
    const std::string content = "0 0 0 1 k 20 100 60 40 re f";
    tt::MiniPdf layered;
    layered.page(content, "", kBoxes);
    layered.rootExtra = "/OCProperties << /OCGs [] /D << >> >>";
    CHECK(contains(gangRefused(files.red, with(write(layered.build()))), "layers"));
    CHECK(contains(gangRefused(files.red, with(pdf(content, "", kBoxes, "/Group << /S /Transparency /CS /DeviceRGB >>"))), "CMYK"));
    tt::MiniPdf tiled;
    const int tile = tiled.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 5 5] /XStep 5 /YStep 5 "
                                  "/Resources << >>", "0 0 0 1 k 0 0 2 2 re f");
    tiled.page("/Pattern cs /P scn 20 100 60 40 re f", "/Pattern << /P " + std::to_string(tile) + " 0 R >>", kBoxes);
    CHECK(contains(gangRefused(files.red, with(write(tiled.build()))), "pattern"));

    auto stale = job(files, GangCutting::Lanes);
    stale.labels[1].source.expectedStat = pexport::FileStat{};
    CHECK(contains(gangRefused(files.red, stale), "changed"));
    gangRefused(files.red, job(files, GangCutting::Lanes), files.blue);
    auto outside = job(files, GangCutting::Lanes);
    outside.labels[0].source.labelPt[2] = 260;
    outside.media = {{900, 300}};
    CHECK(contains(gangRefused(files.red, outside), "not completely on its page"));

    CancellationSource stop;
    const auto output = newPath();
    std::string error;
    PdfPublishResult result;
    CHECK(!writeGangLayout(files.red, output, job(files, GangCutting::Lanes), nullptr, stop.token(),
                           [&](double) { stop.requestCancel(); }, &result, &error));
    CHECK(!fs::exists(fs::u8path(output)));
}

/** Saves a copy of `path` with the page's content, or one of its forms, changed by `change`. */
std::string damage(const std::string& path, const std::string& form, const std::function<void(std::string&)>& change) {
    const auto out = newPath();
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    fz_register_document_handlers(ctx);
    pdf_document* doc = pdf_open_document(ctx, path.c_str());
    pdf_obj* page = pdf_lookup_page_obj(ctx, doc, 0);
    pdf_obj* stream = form.empty() ? pdf_dict_get(ctx, page, PDF_NAME(Contents))
                                   : pdf_dict_gets(ctx, pdf_dict_getp(ctx, page, "Resources/XObject"), form.c_str());
    fz_buffer* buffer = pdf_load_stream(ctx, stream);
    unsigned char* bytes = nullptr;
    const size_t length = fz_buffer_storage(ctx, buffer, &bytes);
    std::string text(reinterpret_cast<const char*>(bytes), length);
    fz_drop_buffer(ctx, buffer);
    const std::string before = text;
    change(text);
    CHECK(text != before);
    fz_buffer* changed = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char*>(text.data()), text.size());
    pdf_update_stream(ctx, doc, stream, changed, 0);
    fz_drop_buffer(ctx, changed);
    pdf_save_document(ctx, doc, out.c_str(), nullptr);
    pdf_drop_document(ctx, doc);
    fz_drop_context(ctx);
    return out;
}
void replaceFirst(std::string& text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    if (at != std::string::npos) text.replace(at, from.size(), to);
}

void damaged() {
    test = "mutations";
    const Job files;
    const auto o = job(files, GangCutting::Lanes);
    const auto good = made(files.red, o, __LINE__);
    if (good.empty()) return;
    std::string error;
    const auto refusedWhen = [&](const std::string& form, const std::function<void(std::string&)>& change) {
        return !checkGangLayout(files.red, damage(good, form, change), o, {}, {}, &error);
    };
    CHECK(refusedWhen("", [](std::string& t) { replaceFirst(t, "/L1 Do", "/L2 Do"); }));
    CHECK(refusedWhen("", [](std::string& t) { t.erase(t.find("q\n"), t.find("Q\n") + 2 - t.find("q\n")); }));
    CHECK(refusedWhen("", [](std::string& t) { replaceFirst(t, " cm\n", " cm\n1 0 0 1 0.5 0 cm\n"); }));
    CHECK(refusedWhen("", [](std::string& t) { t += "0 0 0 1 k 1 1 5 5 re f\n"; }));
    // The structure is right, but a label prints differently: a spot ink is missing, and a part has another colour.
    CHECK(refusedWhen("L2", [](std::string& t) { replaceFirst(t, "/B cs 1 scn 20 100 60 40 re f", ""); }));
    CHECK(refusedWhen("L3", [](std::string& t) { replaceFirst(t, "1 0 0 0 k", "0 1 0 0 k"); }));
}

}  // namespace

int main(int argc, char** argv) {
    const std::string part = argc > 1 ? argv[1] : "";
    const auto wanted = [&](const char* name) { return part.empty() || part == name; };
    if (wanted("artwork")) artwork();
    if (wanted("distortion")) distortion();
    if (wanted("safety")) safety();
    if (wanted("damaged")) damaged();
#ifdef GANG_LAYOUT_MUTANT
    std::printf("%d failures\n", failures);
    return failures ? 0 : 1;
#else
    return failures ? 1 : 0;
#endif
}
