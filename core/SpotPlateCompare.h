#pragma once
#include "TextOutline.h"
#include <map>

namespace pdffix {

/** Compare a rename/merge against a source-name -> output-name map.
 * The expected output plate is the per-pixel maximum of all mapped source plates.
 * Nonmapped plates keep their names. Uses comparePlates' existing pixel tolerance.
 */
PlaneComparison compareMappedPlates(const PageSeparation& original, const PageSeparation& output,
                                    const std::map<std::string, std::string>& names, int level);
}
