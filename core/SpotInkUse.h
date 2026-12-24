#pragma once

#include "Cancellation.h"

#include <array>
#include <map>
#include <string>

namespace pdffix {

/** Where one spot ink is used, for the places a spot -> CMYK values rule cannot reach. */
struct SpotInkUse {
    /** The CMYK equivalent of the full tint, as the PDF defines it. */
    bool hasSolidCmyk = false;
    std::array<float, 4> solidCmyk{};
    bool gradients = false;
    bool images = false;
    /** Part of a DeviceN colour, i.e. mixed with other inks. */
    bool mixedInks = false;
    bool annotations = false;
    bool outsideReplacement() const { return gradients || images || mixedInks || annotations; }
};

struct SpotInkReport {
    std::map<std::string, SpotInkUse> inks;
    /** A DefaultCMYK resource gives DeviceCMYK values another meaning somewhere in the document. */
    bool substitutesDeviceCmyk = false;
};

/**
 * Lists the spot inks in the resources of every page, nested artwork, pattern, soft mask, Type 3
 * font and annotation. Reads resources only, not page content, so an ink can be listed although
 * nothing paints with it.
 */
bool inspectSpotInks(const std::string& path, SpotInkReport* out, std::string* error,
                     const CancellationToken& cancel = {});

/** "gradients, images" for the uses a spot -> CMYK values rule leaves in the spot ink. */
std::string describeUsesOutsideReplacement(const SpotInkUse& use);

}  // namespace pdffix
