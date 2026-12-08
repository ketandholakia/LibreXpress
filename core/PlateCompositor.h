#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "CmykDisplay.h"
#include "PdfSeparationEngine.h"

namespace pdffix {

/** Per-plate state the user controls from the channel panel. */
struct PlateState {
    bool visible = true;
    bool solo = false;
};

/** Per-plate appearance used by the compositor. */
struct PlateStyle {
    /** Solid appearance of the ink in sRGB, 0..1. */
    float r = 1.f;
    float g = 1.f;
    float b = 1.f;
    /** Whether this plate contributes to the composite. */
    bool enabled = true;
    /** True for C, M, Y and K; their coverage adds up to Total Area Coverage. */
    bool isProcess = false;
};

struct CompositeOptions {
    /** TAC (sum of C+M+Y+K, in percent) at or above which pixels are highlighted. */
    float tacThresholdPercent = 300.f;
    /** 0 disables the TAC highlight; 1 paints over-limit pixels solid highlight colour. */
    float highlightStrength = 0.f;
    /**
     * When set (and the page has the four process plates first), C/M/Y/K are converted to sRGB
     * through this profile instead of the simple per-plate absorption model; spot plates are
     * then multiplied on top. Null keeps the simple model.
     */
    const CmykDisplayTransform* cmykTransform = nullptr;
};

/**
 * Resolves plate styles from a page and the user's visible/solo flags.
 * When any plate is soloed, only soloed plates are enabled.
 * `states` may be shorter than the plane list; missing entries default to visible.
 */
std::vector<PlateStyle> makePlateStyles(const PageSeparation& page,
                                        const std::vector<PlateState>& states);

/**
 * Composites enabled plates into 8-bit RGBA (byte order R, G, B, A; A = 255).
 *
 * Colour model (same as the Android app): each plate is a multiplicative
 * absorption filter,  rgb = product_i (1 - coverage_i * (1 - solid_i)),
 * starting from white paper. TAC always sums all four process plates,
 * regardless of visibility or solo state.
 *
 * Rows are processed on several threads. Returns false when the styles do not
 * match the planes, a plane buffer has the wrong size, or `out` is null /
 * `strideBytes` is smaller than width * 4.
 */
bool compositeRgba(const PageSeparation& page, const std::vector<PlateStyle>& styles,
                   const CompositeOptions& options, uint8_t* out, size_t strideBytes);

}  // namespace pdffix
