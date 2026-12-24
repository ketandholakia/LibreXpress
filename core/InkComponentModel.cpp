#include "InkComponentModel.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace pdffix {
namespace {
const char* processNames[] = {"Cyan", "Magenta", "Yellow", "Black"};
bool known(InkValueState s) { return s == InkValueState::Known || s == InkValueState::Zero; }
bool inkSpace(ObservedSpaceClass s) {
    return s == ObservedSpaceClass::DeviceCMYK || s == ObservedSpaceClass::Separation ||
           s == ObservedSpaceClass::DeviceN;
}
template <typename T> void mergeProperty(Property<T>& a, const Property<T>& b) {
    if (a.state == PropertyState::Unknown || b.state == PropertyState::Unknown)
        a.state = PropertyState::Unknown;
    else if (a.state != b.state ||
             (a.state == PropertyState::Known && a.value != b.value))
        a.state = PropertyState::Mixed;
}
struct Paint {
    InkChannelInspection channel;
    bool absentProven = false;
    bool unknown = false;
    bool notApplicable = false;
};
Paint inspectPaint(const PageObject& o, ColorRole role) {
    Paint p;
    auto& c = p.channel;
    c.channel = role;
    c.selectionCount = 1;
    const bool fill = role == ColorRole::Fill;
    const ObjColor& color = fill ? o.fill : o.stroke;
    const bool observed = fill ? o.fillOverprintKnown : o.strokeOverprintKnown;
    c.opm = o.opmKnown && (o.opm == 0 || o.opm == 1)
                ? Property<int>{PropertyState::Known, o.opm} : Property<int>{};
    c.overprint = observed ? Property<bool>{PropertyState::Known,
                                           fill ? o.fillOverprint : o.strokeOverprint}
                          : color.present ? Property<bool>{}
                                          : Property<bool>{PropertyState::NotApplicable, false};
    if (o.inPatternTile || o.type3Font || (o.kind != ObjKind::Path && o.kind != ObjKind::Text)) {
        c.description = o.imageColorspace;
        c.explanation = o.inPatternTile
            ? "Unsupported uniform pattern tint: this is a child callback inside a pattern tile."
            : o.type3Font
                ? "Unsupported Type 3 glyph text: glyph programs cannot be isolated safely."
                : "Unsupported uniform ink inspection: image, mask or shading; no pixel sampling.";
        c.space = ObservedSpaceClass::Unsupported;
        p.unknown = true;
        return p;
    }
    if (!color.present) {
        if (observed) {
            c.explanation = "Unknown: observed channel colour metadata could not be captured.";
            p.unknown = true;
        } else {
            c.explanation = "Not applicable: no paint observation for this channel. Channels are not paired.";
            p.absentProven = true;
            p.notApplicable = true;
            c.processSum.state = PropertyState::NotApplicable;
        }
        return p;
    }
    c.applicableCount = 1;
    if (!color.observedSpace || !color.observedSpace->complete) {
        c.explanation = "Unknown: owned callback colour-space provenance is unavailable.";
        p.unknown = true;
        return p;
    }
    const auto& s = *color.observedSpace;
    c.space = s.classification;
    c.spaceIdentity = s.identity;
    c.description = s.description;
    const bool inks = inkSpace(c.space);
    bool valid = s.componentCount > 0 &&
                 static_cast<size_t>(s.componentCount) == color.comps.size();
    if (c.space == ObservedSpaceClass::DeviceCMYK) valid &= s.componentCount == 4;
    if (c.space == ObservedSpaceClass::Separation || c.space == ObservedSpaceClass::DeviceN)
        valid &= s.names.size() == color.comps.size() && s.identity != 0;
    if (!valid) {
        c.explanation = "Unknown: malformed component count or missing ordered colourant names.";
        p.unknown = true;
        return p;
    }
    bool allValid = true;
    std::set<std::string> uniqueNames;
    double sum = 0;
    std::set<int> process;
    bool special = false;
    for (int i = 0; i < s.componentCount; ++i) {
        InkComponent r;
        r.index = i;
        r.spaceIdentity = c.space == ObservedSpaceClass::DeviceCMYK ? 0 : s.identity;
        r.value = color.comps[static_cast<size_t>(i)];
        r.percentage = inks;
        r.kind = inks ? InkComponentKind::Named : InkComponentKind::Native;
        r.name = c.space == ObservedSpaceClass::DeviceCMYK ? processNames[i] :
                 !s.names.empty() ? s.names[static_cast<size_t>(i)] :
                                   "Native component " + std::to_string(i + 1);
        if (c.space == ObservedSpaceClass::DeviceCMYK) r.processIndex = i;
        // Canonical subtractive names only; no fuzzy/hue/alternate inference.
        if (c.space == ObservedSpaceClass::DeviceN || c.space == ObservedSpaceClass::Separation)
            for (int j = 0; j < 4; ++j)
                if (r.name == processNames[j]) r.processIndex = j;
        if (r.processIndex >= 0) r.kind = InkComponentKind::Process;
        if (inks && r.name == "All") { r.kind = InkComponentKind::SpecialAll; special = true; }
        if (inks && r.name == "None") { r.kind = InkComponentKind::SpecialNone; special = true; }
        const bool finite = std::isfinite(r.value);
        const bool range = !inks || (r.value >= 0 && r.value <= 1);
        if (!finite || !range || r.name.empty() || !uniqueNames.insert(r.name).second) {
            r.state = InkValueState::Unknown;
            r.reason = "Nonfinite/out-of-range component, missing or duplicate colourant identity";
            allValid = false;
        } else {
            r.state = r.value == 0 ? InkValueState::Zero : InkValueState::Known;
            r.presentCount = 1;
        }
        if (c.space == ObservedSpaceClass::Unknown) {
            r.state = InkValueState::Unknown;
            r.reason = "Observed colour-space classification is unknown.";
            allValid = false;
        } else if (c.space == ObservedSpaceClass::Unsupported || c.space == ObservedSpaceClass::Pattern) {
            r.state = InkValueState::Unsupported;
            r.reason = "Native colour-space semantics could not be qualified.";
            allValid = false;
        }
        if (r.processIndex >= 0) { process.insert(r.processIndex); sum += r.value * 100; }
        c.components.push_back(std::move(r));
    }
    p.absentProven = inks && allValid && !special;
    if (allValid && process.size() == 4 && !special)
        c.processSum = {PropertyState::Known, sum};
    else c.processSum.state = allValid ? PropertyState::NotApplicable : PropertyState::Unknown;
    c.hasDeviceCmykPreview = allValid && c.space == ObservedSpaceClass::DeviceCMYK;
    if (c.hasDeviceCmykPreview)
        std::copy(color.comps.begin(), color.comps.end(), c.previewCmyk);
    c.explanation = inks
        ? "Observed callback components, not source-operator identity or final rendered coverage."
        : "Native observed components only; process ink tints unavailable for this colour space.";
    if (c.space == ObservedSpaceClass::DeviceN && process.size() != 4)
        c.explanation += " Incomplete process mapping: no complete CMYK sum.";
    if (special) c.explanation += " All/None are special PDF colourants, not ordinary spot inks.";
    if (c.space == ObservedSpaceClass::Pattern)
        c.explanation = "Unsupported uniform pattern tint; native callback values cannot qualify a source pattern.";
    return p;
}
using Key = std::tuple<uint64_t, int, std::string>;
Key key(const InkComponent& r) { return {r.spaceIdentity, r.index, r.name}; }
InkChannelInspection aggregate(const std::vector<Paint>& paints,
                               const InkInspectionInventory& inv, bool showAll) {
    InkChannelInspection c = paints.front().channel;
    c.components.clear();
    c.selectionCount = static_cast<int>(paints.size());
    c.applicableCount = 0;
    std::map<Key, InkComponent> rows;
    std::vector<Key> order;
    for (const auto& p : paints) {
        c.applicableCount += p.channel.applicableCount;
        if (p.channel.space != c.space || p.channel.description != c.description)
            c.mixedSpaces = true;
        if ((c.space == ObservedSpaceClass::Separation || c.space == ObservedSpaceClass::DeviceN) &&
            p.channel.spaceIdentity != c.spaceIdentity)
            c.mixedSpaces = true;
        mergeProperty(c.processSum, p.channel.processSum);
        mergeProperty(c.overprint, p.channel.overprint);
        mergeProperty(c.opm, p.channel.opm);
        for (const auto& r : p.channel.components)
            if (rows.emplace(key(r), r).second) order.push_back(key(r));
    }
    for (const auto& k : order) {
        auto r = rows.at(k);
        int present = 0, absent = 0, unknown = 0, unsupported = 0;
        bool different = false;
        for (const auto& p : paints) {
            auto found = std::find_if(p.channel.components.begin(), p.channel.components.end(),
                                      [&](const InkComponent& v) { return key(v) == k; });
            if (found == p.channel.components.end()) {
                // Same displayed name but another definition is NOT an absent ink.
                const bool alias = std::any_of(p.channel.components.begin(), p.channel.components.end(),
                                               [&](const InkComponent& v) { return v.name == r.name; });
                if (p.absentProven && !alias) ++absent; else ++unknown;
            } else if (found->state == InkValueState::Unsupported) ++unsupported;
            else if (!known(found->state)) ++unknown;
            else { ++present; different |= found->value != r.value; }
        }
        r.presentCount = present;
        if (unknown) r.state = InkValueState::Unknown;
        else if (unsupported) r.state = InkValueState::Unsupported;
        else if (present && absent) r.state = InkValueState::MixedPresence;
        else if (different) r.state = InkValueState::Mixed;
        // A distinct definition token is visible even for equal named mappings.
        if (r.spaceIdentity) r.reason += " Observed mapping #" + std::to_string(r.spaceIdentity) + ".";
        c.components.push_back(std::move(r));
    }
    if (c.mixedSpaces) {
        c.description = "Mixed colour spaces";
        c.explanation = "Incompatible observed spaces: no averaging or name-only equivalence. " +
                        std::to_string(c.applicableCount) + "/" +
                        std::to_string(c.selectionCount) + " channel observations applicable.";
        c.hasDeviceCmykPreview = false;
    }
    if (c.processSum.state != PropertyState::Known) c.hasDeviceCmykPreview = false;
    for (const auto& r : c.components)
        if (!known(r.state)) c.hasDeviceCmykPreview = false;
    for (auto& r : c.components) {
        const auto it = std::find_if(inv.inks.begin(), inv.inks.end(), [&](const InkInventoryEntry& e) {
            return r.name == e.name && r.processIndex == e.processIndex;
        });
        r.inInventory = it != inv.inks.end();
        if (!r.inInventory && (r.kind == InkComponentKind::Process || r.kind == InkComponentKind::Named))
            r.reason += " Not listed in cached inventory.";
        // Only inventory identity colour, never a tint preview.
        if (r.kind == InkComponentKind::Named && it != inv.inks.end() && it->hasDisplayRgb) {
            r.hasIdentificationRgb = true;
            r.identificationRgb = it->displayRgb;
            r.swatchProvenance = InkSwatchProvenance::AlternateIdentification;
        }
    }
    if (showAll) for (const auto& e : inv.inks) {
        if (e.processIndex < -1 || e.processIndex > 3 || e.name.empty()) continue;
        if (std::any_of(c.components.begin(), c.components.end(), [&](const InkComponent& r) {
                return r.name == e.name && r.processIndex == e.processIndex;
            })) continue;
        InkComponent r;
        r.name = e.name; r.processIndex = e.processIndex;
        r.kind = e.processIndex >= 0 ? InkComponentKind::Process : InkComponentKind::Named;
        if (e.name == "All") r.kind = InkComponentKind::SpecialAll;
        if (e.name == "None") r.kind = InkComponentKind::SpecialNone;
        r.inInventory = true;
        r.state = InkValueState::Absent;
        if (std::all_of(paints.begin(), paints.end(), [](const Paint& p) { return p.notApplicable; }))
            r.state = InkValueState::NotApplicable;
        for (const auto& p : paints) if (!p.absentProven) {
            r.state = p.channel.space == ObservedSpaceClass::Unsupported
                          ? InkValueState::Unsupported : InkValueState::Unknown;
            break;
        }
        r.reason = "Inventory availability is not evidence of presence in selected paint.";
        r.hasIdentificationRgb = e.hasDisplayRgb;
        r.identificationRgb = e.displayRgb;
        r.swatchProvenance = e.hasDisplayRgb ? InkSwatchProvenance::AlternateIdentification
                                           : InkSwatchProvenance::Unavailable;
        c.components.push_back(std::move(r));
    }
    // Process first, then preserve native ordered named components. Inventory
    // extras follow existing inventory order. Original indexes remain explicit.
    std::stable_sort(c.components.begin(), c.components.end(), [](const InkComponent& a, const InkComponent& b) {
        return (a.processIndex < 0 ? 4 : a.processIndex) <
               (b.processIndex < 0 ? 4 : b.processIndex);
    });
    return c;
}
}
InkInspectionInventory inkInventoryFromPage(const PageSeparation& page) {
    InkInspectionInventory inv;
    inv.pageIndex = page.pageIndex;
    for (const auto& p : page.planes) {
        const int i = p.kind == kInkSpot ? -1 : static_cast<int>(p.kind);
        if (i < -1 || i > 3) continue;
        inv.inks.push_back({i >= 0 ? processNames[i] : p.name, i, true, p.rgb});
    }
    return inv;
}
bool inspectInkComponents(const PageObjects& page, const PropertyContext& current,
                           const PropertySelection& selection,
                           const InkInspectionInventory& inventory, bool showAll,
                           InkSelectionInspection* out, bool ignoreUnpaintedChannels) {
    if (!out) return false;
    *out = {};
    if (current.pageIndex < 0 || current.documentVersion < 0 || current.documentVersion > 1)
        return false;
    if (inventory.pageIndex >= 0 && inventory.pageIndex != current.pageIndex) return false;
    ObjectPropertySummary validated;
    if (!summarizeObjectProperties(page, current, selection, &validated)) return false;
    std::vector<Paint> fills, strokes;
    for (int id : selection.ids) {
        const auto& o = page.objects[static_cast<size_t>(id)];
        fills.push_back(inspectPaint(o, ColorRole::Fill));
        strokes.push_back(inspectPaint(o, ColorRole::Stroke));
    }
    const auto omitUnpainted = [ignoreUnpaintedChannels](std::vector<Paint>& paints) {
        if (!ignoreUnpaintedChannels ||
            std::all_of(paints.begin(), paints.end(), [](const Paint& p) { return p.notApplicable; })) return;
        paints.erase(std::remove_if(paints.begin(), paints.end(),
                                    [](const Paint& p) { return p.notApplicable; }), paints.end());
    };
    omitUnpainted(fills);
    omitUnpainted(strokes);
    out->context = current;
    out->observationIds = selection.ids;
    out->fill = aggregate(fills, inventory, showAll);
    out->stroke = aggregate(strokes, inventory, showAll);
    return true;
}
const char* inkValueStateName(InkValueState s) {
    switch (s) {
    case InkValueState::Known: return "Present";
    case InkValueState::Zero: return "Present, zero tint";
    case InkValueState::Absent: return "Absent";
    case InkValueState::Mixed: return "Mixed";
    case InkValueState::MixedPresence: return "Mixed presence";
    case InkValueState::Unknown: return "Unknown";
    case InkValueState::Unsupported: return "Unsupported";
    case InkValueState::NotApplicable: return "Not applicable";
    } return "Unknown";
}
const char* observedSpaceName(ObservedSpaceClass s) {
    switch (s) {
    case ObservedSpaceClass::DeviceCMYK: return "DeviceCMYK";
    case ObservedSpaceClass::DeviceRGB: return "DeviceRGB";
    case ObservedSpaceClass::DeviceGray: return "DeviceGray";
    case ObservedSpaceClass::Separation: return "Separation";
    case ObservedSpaceClass::DeviceN: return "DeviceN (NChannel source subtype unavailable)";
    case ObservedSpaceClass::NChannel: return "NChannel";
    case ObservedSpaceClass::ICCBased: return "ICC-backed / calibrated (source subtype unavailable)";
    case ObservedSpaceClass::Lab: return "Lab";
    case ObservedSpaceClass::CalRGB: return "CalRGB";
    case ObservedSpaceClass::CalGray: return "CalGray";
    case ObservedSpaceClass::Indexed: return "Indexed";
    case ObservedSpaceClass::Pattern: return "Pattern";
    case ObservedSpaceClass::Unsupported: return "Unsupported";
    default: return "Unknown";
    }
}
} // namespace pdffix
