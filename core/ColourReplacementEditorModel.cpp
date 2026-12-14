#include "ColourReplacementEditorModel.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace pdffix {
namespace {
bool validComponent(double value) {
    return std::isfinite(value) && value >= 0 && value <= 1;
}
}

std::optional<CmykComponents> replacementSample(const InkChannelInspection& paint) {
    if (paint.space != ObservedSpaceClass::DeviceCMYK || !paint.hasDeviceCmykPreview ||
        paint.mixedSpaces || paint.applicableCount == 0)
        return std::nullopt;
    CmykComponents result;
    std::copy_n(paint.previewCmyk, result.size(), result.begin());
    if (!std::all_of(result.begin(), result.end(), validComponent)) return std::nullopt;
    return result;
}

std::optional<float> replacementNativeValue(double percent) {
    if (!std::isfinite(percent) || percent < 0 || percent > 100) return std::nullopt;
    return static_cast<float>(percent / 100.0);
}

const InkComponent* spotReplacementSample(const InkChannelInspection& paint) {
    if (paint.space != ObservedSpaceClass::Separation || paint.mixedSpaces || paint.applicableCount == 0)
        return nullptr;
    const auto ink = std::find_if(paint.components.begin(), paint.components.end(), [](const InkComponent& row) {
        return row.index == 0 && row.kind == InkComponentKind::Named && row.percentage &&
               (row.state == InkValueState::Known || row.state == InkValueState::Zero) &&
               validComponent(row.value);
    });
    return ink == paint.components.end() ? nullptr : &*ink;
}

std::optional<ReplaceRule> makeSpotTintReplacement(const InkComponent& source, float target,
                                                   const SpotTintEligibility& context,
                                                   std::string* error) {
    ReplaceRule rule;
    rule.mode = ReplaceRule::Mode::SetSpotTint;
    rule.source.present = true;
    rule.source.kind = ColorSpaceKind::Separation;
    rule.source.colorants = {source.name};
    rule.source.comps = {static_cast<float>(source.value)};
    rule.spotTint = target;
    rule.spotSourceSha256 = context.sourceSha256;
    const auto ink = context.inks.find(source.name);
    if (ink != context.inks.end()) rule.spotDefinition = ink->second.definition;
    if (!spotTintRuleEligible(context, rule, error)) return std::nullopt;
    return rule;
}

double replacementPercent(float native) {
    return static_cast<double>(native) * 100.0;
}

double replacementProcessSum(const CmykComponents& native) {
    return std::accumulate(native.begin(), native.end(), 0.0,
                           [](double sum, float value) { return sum + replacementPercent(value); });
}

std::optional<ReplaceRule> makeCmykReplacement(const CmykComponents& source,
                                              const CmykComponents& target, float tolerance) {
    if (source == target || !validComponent(tolerance) ||
        !std::all_of(source.begin(), source.end(), validComponent) ||
        !std::all_of(target.begin(), target.end(), validComponent)) return std::nullopt;
    ReplaceRule rule;
    rule.source.present = true;
    rule.source.kind = ColorSpaceKind::Cmyk;
    rule.source.comps.assign(source.begin(), source.end());
    rule.tolerance = tolerance;
    rule.deviceCmykOnly = true;
    std::copy(target.begin(), target.end(), rule.cmyk);
    return rule;
}
} // namespace pdffix
