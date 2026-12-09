#include "CmykDisplay.h"

#include "MupdfContext.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

#if PDFFIX_HAVE_MUPDF
extern "C" {
#include <mupdf/fitz.h>
}
#endif

namespace pdffix {

#if PDFFIX_HAVE_MUPDF
namespace {

// Samples the profile into `table` (grid^4 * 3 floats). Only POD locals live across the
// fz_try so a MuPDF longjmp cannot skip a destructor.
bool sampleProfile(const unsigned char* icc, size_t size, float* table, int grid, char* message,
                   size_t messageSize) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        std::snprintf(message, messageSize, "Cannot create a colour-management context.");
        return false;
    }
    fz_buffer* buffer = nullptr;
    fz_colorspace* cmyk = nullptr;
    int ok = 0;
    fz_var(buffer);
    fz_var(cmyk);
    fz_try(ctx) {
        buffer = fz_new_buffer_from_copied_data(ctx, icc, size);
        cmyk = fz_new_icc_colorspace(ctx, FZ_COLORSPACE_CMYK, 0, "display-cmyk", buffer);
        const float step = 1.f / static_cast<float>(grid - 1);
        float* out = table;
        for (int c = 0; c < grid; ++c)
            for (int m = 0; m < grid; ++m)
                for (int y = 0; y < grid; ++y)
                    for (int k = 0; k < grid; ++k) {
                        const float src[4] = {c * step, m * step, y * step, k * step};
                        float dst[3] = {0.f, 0.f, 0.f};
                        fz_convert_color(ctx, cmyk, src, fz_device_rgb(ctx), dst, nullptr,
                                         fz_default_color_params);
                        for (int i = 0; i < 3; ++i)
                            *out++ = dst[i] < 0.f ? 0.f : (dst[i] > 1.f ? 1.f : dst[i]);
                    }
        ok = 1;
    }
    fz_always(ctx) {
        fz_drop_buffer(ctx, buffer);
        fz_drop_colorspace(ctx, cmyk);
    }
    fz_catch(ctx) {
        std::snprintf(message, messageSize, "%s", fz_caught_message(ctx));
        ok = 0;
    }
    fz_drop_context(ctx);
    return ok != 0;
}

}  // namespace
#endif

std::shared_ptr<const CmykDisplayTransform> CmykDisplayTransform::fromIccFile(
    const std::string& path, std::string* error) {
#if !PDFFIX_HAVE_MUPDF
    (void)path;
    if (error) *error = "CMYK display profiles need MuPDF.";
    return nullptr;
#else
    namespace fs = std::filesystem;
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) {
        if (error) *error = "Cannot open the ICC profile.";
        return nullptr;
    }
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)),
                                           std::istreambuf_iterator<char>());
    if (bytes.size() < 128) {
        if (error) *error = "The file is not an ICC profile.";
        return nullptr;
    }
    std::shared_ptr<CmykDisplayTransform> result(new CmykDisplayTransform());
    result->grid_ = kGrid;
    result->table_.assign(static_cast<size_t>(kGrid) * kGrid * kGrid * kGrid * 3, 0.f);
    char message[512] = {};
    if (!sampleProfile(bytes.data(), bytes.size(), result->table_.data(), kGrid, message,
                       sizeof(message))) {
        if (error) *error = message[0] ? message : "The ICC profile could not be used.";
        return nullptr;
    }
    result->name_ = fs::u8path(path).stem().u8string();
    return result;
#endif
}

std::shared_ptr<const CmykDisplayTransform> CmykDisplayTransform::fromTable(
    std::vector<float> table, int grid, std::string name) {
    if (grid < 2 || table.size() != static_cast<size_t>(grid) * grid * grid * grid * 3)
        return nullptr;
    std::shared_ptr<CmykDisplayTransform> result(new CmykDisplayTransform());
    result->grid_ = grid;
    result->table_ = std::move(table);
    result->name_ = std::move(name);
    return result;
}

void CmykDisplayTransform::toRgb(float c, float m, float y, float k, float rgb[3]) const {
    const int n = grid_;
    const float scale = static_cast<float>(n - 1);
    float pos[4] = {c, m, y, k};
    int base[4];
    float frac[4];
    for (int i = 0; i < 4; ++i) {
        const float v = std::clamp(pos[i], 0.f, 1.f) * scale;
        int b = static_cast<int>(v);
        if (b > n - 2) b = n - 2;
        base[i] = b;
        frac[i] = v - static_cast<float>(b);
    }
    const size_t stride[4] = {static_cast<size_t>(n) * n * n * 3, static_cast<size_t>(n) * n * 3,
                              static_cast<size_t>(n) * 3, 3};
    const float* origin = table_.data() + base[0] * stride[0] + base[1] * stride[1] +
                          base[2] * stride[2] + base[3] * stride[3];
    float r = 0.f, g = 0.f, b = 0.f;
    for (int corner = 0; corner < 16; ++corner) {
        float weight = 1.f;
        size_t offset = 0;
        for (int axis = 0; axis < 4; ++axis) {
            const bool hi = (corner >> axis) & 1;
            weight *= hi ? frac[axis] : 1.f - frac[axis];
            if (hi) offset += stride[axis];
        }
        if (weight <= 0.f) continue;
        const float* p = origin + offset;
        r += weight * p[0];
        g += weight * p[1];
        b += weight * p[2];
    }
    rgb[0] = r;
    rgb[1] = g;
    rgb[2] = b;
}

}  // namespace pdffix
