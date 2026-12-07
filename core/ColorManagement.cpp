#include "ColorManagement.h"

#include <cmath>
#include <mutex>

#if PDFFIX_HAVE_LCMS2
#include <lcms2.h>
#endif

namespace pdffix {
namespace {

#if PDFFIX_HAVE_LCMS2
/**
 * Lazily built Lab(D50) -> sRGB transform.
 *
 * MuPDF reports separation alternates in CIE Lab with the D50 white point
 * (FZ_DEFAULT_LAB_WHITEPOINT = 0.9642, 1.0, 0.8249), which is exactly what
 * cmsCreateLab4Profile(NULL) describes. A relative colorimetric transform with
 * black point compensation off keeps the tint values predictable for proofing.
 */
struct LabToSrgbPipeline {
    cmsHTRANSFORM transform = nullptr;

    LabToSrgbPipeline() {
        cmsHPROFILE lab = cmsCreateLab4Profile(nullptr);
        cmsHPROFILE srgb = cmsCreate_sRGBProfile();
        if (lab && srgb) {
            transform = cmsCreateTransform(
                lab, TYPE_Lab_DBL, srgb, TYPE_RGB_DBL,
                INTENT_RELATIVE_COLORIMETRIC, 0);
        }
        if (lab) cmsCloseProfile(lab);
        if (srgb) cmsCloseProfile(srgb);
    }

    ~LabToSrgbPipeline() {
        if (transform) cmsDeleteTransform(transform);
    }
};

float clamp01(float v) {
    return v < 0.f ? 0.f : (v > 1.f ? 1.f : v);
}
#endif

}  // namespace

bool isLcmsLinked() {
#if PDFFIX_HAVE_LCMS2
    return true;
#else
    return false;
#endif
}

RgbF labToSrgb(const LabF& lab) {
#if PDFFIX_HAVE_LCMS2
    static std::once_flag once;
    static LabToSrgbPipeline* pipeline = nullptr;
    std::call_once(once, [] { pipeline = new LabToSrgbPipeline(); });

    if (pipeline && pipeline->transform) {
        cmsCIELab in{};
        in.L = lab.l;
        in.a = lab.a;
        in.b = lab.b;

        double out[3] = {0.0, 0.0, 0.0};
        // A transform is read-only state; concurrent cmsDoTransform calls on the
        // same transform are safe, but serialise anyway, this path is cold.
        static std::mutex transformMutex;
        {
            std::lock_guard<std::mutex> lock(transformMutex);
            cmsDoTransform(pipeline->transform, &in, out, 1);
        }

        RgbF rgb;
        rgb.r = clamp01(static_cast<float>(out[0]));
        rgb.g = clamp01(static_cast<float>(out[1]));
        rgb.b = clamp01(static_cast<float>(out[2]));
        return rgb;
    }
#endif
    return labToSrgbAnalytic(lab);
}

RgbF labToSrgbAnalytic(const LabF& lab) {
    // CIE L*a*b* (D50) -> D50 XYZ -> Bradford-adapted linear sRGB -> gamma-encoded sRGB.
    const double fy = (lab.l + 16.0) / 116.0;
    const double fx = fy + lab.a / 500.0;
    const double fz = fy - lab.b / 200.0;

    auto pivotInv = [](double t) {
        const double t3 = t * t * t;
        return t3 > 0.008856 ? t3 : (t - 16.0 / 116.0) / 7.787;
    };

    // Reference white D50.
    const double x = 0.9642 * pivotInv(fx);
    const double y = 1.0000 * pivotInv(fy);
    const double z = 0.8249 * pivotInv(fz);

    // Bradford-adapted D50 XYZ -> linear sRGB (D65).
    double r =  3.1338561 * x - 1.6168667 * y - 0.4906146 * z;
    double g = -0.9787684 * x + 1.9161415 * y + 0.0334540 * z;
    double b =  0.0719453 * x - 0.2289914 * y + 1.4052427 * z;

    auto encode = [](double v) {
        v = v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
        const double srgb = v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
        return static_cast<float>(srgb);
    };

    RgbF out;
    out.r = encode(r);
    out.g = encode(g);
    out.b = encode(b);
    return out;
}

}  // namespace pdffix
