#include "SpotPlateCompare.h"
#include <algorithm>
#include <set>

namespace pdffix {
PlaneComparison compareMappedPlates(const PageSeparation& original, const PageSeparation& output,
                                    const std::map<std::string, std::string>& names, int level) {
    PlaneComparison failure;
    const size_t pixels = static_cast<size_t>(original.widthPx) * original.heightPx;
    if (original.widthPx <= 0 || original.heightPx <= 0 || original.widthPx != output.widthPx ||
        original.heightPx != output.heightPx) {
        failure.note = "The two renders have different sizes.";
        return failure;
    }
    PageSeparation expected = original;
    expected.planes.clear();
    std::set<std::string> seenSource;
    for (const InkPlane& plate : original.planes) {
        if (plate.pixels.size() != pixels || !seenSource.insert(plate.name).second) {
            failure.note = "An original plate has invalid pixels or a duplicate name.";
            return failure;
        }
        auto name = names.find(plate.name);
        const std::string& destination = name == names.end() ? plate.name : name->second;
        if (name != names.end() && plate.kind != kInkSpot) {
            failure.note = "Only spot plates may be renamed.";
            return failure;
        }
        if (destination.empty()) {
            failure.note = "An output plate name is empty.";
            return failure;
        }
        auto found = std::find_if(expected.planes.begin(), expected.planes.end(),
                                  [&](const InkPlane& item) { return item.name == destination; });
        if (found == expected.planes.end()) {
            expected.planes.push_back(plate);
            expected.planes.back().name = destination;
        } else {
            // Process inks cannot be merged with another plate.
            if (plate.kind != kInkSpot || found->kind != kInkSpot) {
                failure.note = "A process plate cannot be merged.";
                return failure;
            }
            for (size_t i = 0; i < pixels; ++i)
                found->pixels[i] = std::max(found->pixels[i], plate.pixels[i]);
        }
    }
    for (const auto& mapping : names) {
        if (!seenSource.count(mapping.first)) {
            failure.note = "The mapping refers to a nonexistent source plate: " + mapping.first;
            return failure;
        }
    }
    std::sort(expected.planes.begin(), expected.planes.end(),
              [](const InkPlane& a, const InkPlane& b) { return a.name < b.name; });
    PageSeparation sorted = output;
    std::sort(sorted.planes.begin(), sorted.planes.end(),
              [](const InkPlane& a, const InkPlane& b) { return a.name < b.name; });
    if (sorted.planes.size() == expected.planes.size()) {
        for (size_t i = 0; i < sorted.planes.size(); ++i) {
            if (sorted.planes[i].kind != expected.planes[i].kind) {
                failure.note = "An output plate has a different ink kind.";
                return failure;
            }
        }
    }
    return comparePlates(expected, sorted, level);
}
}
