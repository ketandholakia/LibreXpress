// Feasibility experiment only. No production code calls ZXing directly yet.
#include <mupdf/fitz.h>
#include <ReadBarcode.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>

static int encode(const char* type, const char* text, const char* path, int ecLevel = 2) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return 1;
    fz_pixmap* pix = nullptr;
    FILE* file = nullptr;
    int result = 1;
    fz_var(pix);
    fz_var(file);
    fz_try(ctx) {
        pix = fz_new_barcode_pixmap(ctx, fz_barcode_type_from_string(type), text, 4, ecLevel, 1, 0);
        file = std::fopen(path, "wb");
        if (!file) fz_throw(ctx, FZ_ERROR_SYSTEM, "cannot create PGM");
        std::fprintf(file, "P5\n%d %d\n255\n", pix->w, pix->h);
        for (int y = 0; y < pix->h; ++y)
            if (std::fwrite(pix->samples + y * pix->stride, 1, pix->w, file) != size_t(pix->w))
                fz_throw(ctx, FZ_ERROR_SYSTEM, "PGM write failed");
        result = 0;
    }
    fz_always(ctx) {
        if (file) std::fclose(file);
        fz_drop_pixmap(ctx, pix);
    }
    fz_catch(ctx) std::fprintf(stderr, "encode: %s\n", fz_caught_message(ctx));
    fz_drop_context(ctx);
    return result;
}

static int decode(const char* path, int dpi) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return 1;
    fz_document* doc = nullptr;
    fz_page* page = nullptr;
    fz_pixmap* pix = nullptr;
    fz_rect bounds = fz_empty_rect;
    int pageCount = 0, result = 1;
    bool anyFailure = false;
    fz_var(doc); fz_var(page); fz_var(pix);
    fz_try(ctx) {
        fz_register_document_handlers(ctx);  // a fresh context has none, so open would fail
        doc = fz_open_document(ctx, path);
        pageCount = fz_count_pages(ctx, doc);
        result = 0;
    }
    fz_catch(ctx) std::fprintf(stderr, "open: %s\n", fz_caught_message(ctx));
    for (int i = 0; result == 0 && i < pageCount; ++i) {
        auto start = std::chrono::steady_clock::now();
        fz_try(ctx) {
            page = fz_load_page(ctx, doc, i);
            bounds = fz_bound_page(ctx, page);
            // Same crop-relative, top-left origin as ObjectScanner. The page's
            // intrinsic /Rotate is included in fz_bound_page/fz_run_page.
            const float scale = float(dpi) / 72.f;
            const fz_matrix ctm = fz_concat(fz_translate(-bounds.x0, -bounds.y0),
                                             fz_scale(scale, scale));
            const fz_irect box = {0, 0, int((bounds.x1-bounds.x0)*scale+0.5f),
                                   int((bounds.y1-bounds.y0)*scale+0.5f)};
            pix = fz_new_pixmap_with_bbox(ctx, fz_device_gray(ctx), box, nullptr, 0);
            fz_clear_pixmap_with_value(ctx, pix, 255);
            fz_device* dev = fz_new_draw_device(ctx, ctm, pix);
            fz_try(ctx) fz_run_page(ctx, page, dev, fz_identity, nullptr);
            fz_always(ctx) fz_close_device(ctx, dev);
            fz_catch(ctx) { fz_drop_device(ctx, dev); fz_rethrow(ctx); }
            fz_drop_device(ctx, dev);
        }
        fz_catch(ctx) {
            std::fprintf(stderr, "render page %d: %s\n", i+1, fz_caught_message(ctx));
            result = 1;
        }
        if (!result) {
            // ZXing is a C++ API: keep it entirely outside MuPDF's longjmp frames.
            try {
                ZXing::ImageView image(pix->samples, pix->w, pix->h, ZXing::ImageFormat::Lum,
                                      pix->stride);
                const auto found = ZXing::ReadBarcodes(image);
                const auto elapsed = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - start).count();
                std::printf("page=%d dpi=%d render+decode_ms=%.3f count=%zu pixels=%dx%d\n",
                            i+1, dpi, elapsed, found.size(), pix->w, pix->h);
                for (const auto& barcode : found) {
                    if (!barcode.isValid()) continue;
                    auto pos = barcode.position();
                    std::printf("  format=%s text=%s corners_pt=", ZXing::ToString(barcode.format()).c_str(),
                                barcode.text().c_str());
                    for (auto pt : pos)
                        std::printf("(%.2f,%.2f)", pt.x * 72.0/dpi, pt.y * 72.0/dpi);
                    std::printf("\n");
                }
            } catch (const std::exception& e) {
                // Report and keep going so every page gets measured; the exit code still shows it.
                std::printf("page=%d dpi=%d ZXING_EXCEPTION=%s pixels=%dx%d\n", i+1, dpi, e.what(),
                            pix->w, pix->h);
                anyFailure = true;
            }
        }
        fz_drop_pixmap(ctx, pix); pix = nullptr;
        fz_drop_page(ctx, page); page = nullptr;
    }
    fz_drop_document(ctx, doc);
    fz_drop_context(ctx);
    return result != 0 || anyFailure ? 1 : 0;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // keep per-page lines if a later page crashes
    if ((argc == 5 || argc == 6) && std::strcmp(argv[1], "--encode") == 0)
        return encode(argv[2], argv[3], argv[4], argc == 6 ? std::atoi(argv[5]) : 2);
    if (argc == 4 && std::strcmp(argv[1], "--decode") == 0)
        return decode(argv[2], std::atoi(argv[3]));
    std::fprintf(stderr, "usage: phase5_barcode_spike --encode TYPE TEXT PGM [EC] | --decode PDF DPI\n");
    return 2;
}
