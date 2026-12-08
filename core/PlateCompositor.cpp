#include "PlateCompositor.h"

#include <algorithm>
#include <thread>

namespace pdffix {
namespace {

constexpr float kHighlight[3] = {1.f, 0.18f, 0.45f};

inline uint8_t toByte(float v) {
    const int i = static_cast<int>(v * 255.f + 0.5f);
    return static_cast<uint8_t>(i < 0 ? 0 : (i > 255 ? 255 : i));
}

struct Job {
    const PageSeparation* page;
    const std::vector<PlateStyle>* styles;
    float tacThreshold;
    float strength;
    uint8_t* out;
    size_t stride;
    const CmykDisplayTransform* cmyk;  // null: simple absorption model
};

void compositeRows(const Job& job, int rowBegin, int rowEnd) {
    const PageSeparation& page = *job.page;
    const std::vector<PlateStyle>& styles = *job.styles;
    const size_t planeCount = styles.size();
    const size_t width = static_cast<size_t>(page.widthPx);
    const bool highlight = job.strength > 0.f;

    for (int y = rowBegin; y < rowEnd; ++y) {
        uint8_t* dst = job.out + static_cast<size_t>(y) * job.stride;
        const size_t rowOffset = static_cast<size_t>(y) * width;

        for (size_t x = 0; x < width; ++x) {
            float r = 1.f;
            float g = 1.f;
            float b = 1.f;
            float tac = 0.f;
            float ink[4] = {0.f, 0.f, 0.f, 0.f};

            for (size_t i = 0; i < planeCount; ++i) {
                const PlateStyle& style = styles[i];
                const float coverage =
                    static_cast<float>(page.planes[i].pixels[rowOffset + x]) * (1.f / 255.f);
                if (style.isProcess) tac += coverage;
                if (job.cmyk && i < 4) {  // process plates go through the profile below
                    if (style.enabled) ink[i] = coverage;
                    continue;
                }
                if (!style.enabled || coverage <= 0.f) continue;

                r *= 1.f - coverage * (1.f - style.r);
                g *= 1.f - coverage * (1.f - style.g);
                b *= 1.f - coverage * (1.f - style.b);
            }

            if (job.cmyk) {
                float base[3];
                job.cmyk->toRgb(ink[0], ink[1], ink[2], ink[3], base);
                r *= base[0];
                g *= base[1];
                b *= base[2];
            }

            if (highlight && tac * 100.f >= job.tacThreshold) {
                r += (kHighlight[0] - r) * job.strength;
                g += (kHighlight[1] - g) * job.strength;
                b += (kHighlight[2] - b) * job.strength;
            }

            uint8_t* px = dst + x * 4;
            px[0] = toByte(r);
            px[1] = toByte(g);
            px[2] = toByte(b);
            px[3] = 255;
        }
    }
}

}  // namespace

std::vector<PlateStyle> makePlateStyles(const PageSeparation& page,
                                        const std::vector<PlateState>& states) {
    bool anySoloed = false;
    for (size_t i = 0; i < page.planes.size(); ++i) {
        if (i < states.size() && states[i].solo) anySoloed = true;
    }

    std::vector<PlateStyle> styles;
    styles.reserve(page.planes.size());
    for (size_t i = 0; i < page.planes.size(); ++i) {
        const InkPlane& plane = page.planes[i];
        const PlateState state = i < states.size() ? states[i] : PlateState{};

        PlateStyle style;
        style.r = plane.rgb.r;
        style.g = plane.rgb.g;
        style.b = plane.rgb.b;
        style.isProcess = plane.kind != kInkSpot;
        style.enabled = anySoloed ? state.solo : state.visible;
        styles.push_back(style);
    }
    return styles;
}

bool compositeRgba(const PageSeparation& page, const std::vector<PlateStyle>& styles,
                   const CompositeOptions& options, uint8_t* out, size_t strideBytes) {
    if (!out || page.widthPx <= 0 || page.heightPx <= 0) return false;
    if (styles.size() != page.planes.size()) return false;
    if (strideBytes < static_cast<size_t>(page.widthPx) * 4) return false;

    const size_t pixelCount = static_cast<size_t>(page.widthPx) * static_cast<size_t>(page.heightPx);
    for (const InkPlane& plane : page.planes) {
        if (plane.pixels.size() != pixelCount) return false;
    }

    Job job;
    job.page = &page;
    job.styles = &styles;
    job.tacThreshold = options.tacThresholdPercent;
    job.strength = std::clamp(options.highlightStrength, 0.f, 1.f);
    job.out = out;
    job.stride = strideBytes;
    job.cmyk = nullptr;
    if (options.cmykTransform && page.planes.size() >= 4 && styles.size() >= 4) {
        bool processFirst = true;
        for (size_t i = 0; i < 4; ++i) {
            if (page.planes[i].kind != static_cast<InkKind>(i) || !styles[i].isProcess)
                processFirst = false;
        }
        if (processFirst) job.cmyk = options.cmykTransform;
    }

    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    const int threads = static_cast<int>(std::min<unsigned>(hw, 8u));
    const int rows = page.heightPx;

    // Small pages are not worth the thread start-up cost.
    if (threads <= 1 || pixelCount < 200000) {
        compositeRows(job, 0, rows);
        return true;
    }

    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(threads));
    const int chunk = (rows + threads - 1) / threads;
    for (int t = 0; t < threads; ++t) {
        const int begin = t * chunk;
        const int end = std::min(rows, begin + chunk);
        if (begin >= end) break;
        workers.emplace_back([&job, begin, end] { compositeRows(job, begin, end); });
    }
    for (std::thread& w : workers) w.join();
    return true;
}

}  // namespace pdffix
