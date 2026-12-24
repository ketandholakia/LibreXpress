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
    if (source == target) return std::nullopt;
    return makeIntegratedCmykRule(source, target, tolerance, ReplaceRule::OverprintChange::Preserve,
                                  ReplaceRule::OverprintChange::Preserve,
                                  ReplaceRule::OpmChange::Preserve,
                                  ReplaceRule::ChannelScope::FillAndStroke, nullptr);
}

namespace {
bool validOverprintArgs(ReplaceRule::OverprintChange fillOp, ReplaceRule::OverprintChange strokeOp,
                        ReplaceRule::OpmChange opm, ReplaceRule::ChannelScope scope,
                        std::string* error) {
    const auto validOp = [](ReplaceRule::OverprintChange v) {
        return v == ReplaceRule::OverprintChange::Preserve ||
               v == ReplaceRule::OverprintChange::Enable ||
               v == ReplaceRule::OverprintChange::Disable;
    };
    const auto validOpm = [](ReplaceRule::OpmChange v) {
        return v == ReplaceRule::OpmChange::Preserve || v == ReplaceRule::OpmChange::Zero ||
               v == ReplaceRule::OpmChange::One;
    };
    const auto validScope = [](ReplaceRule::ChannelScope v) {
        return v == ReplaceRule::ChannelScope::FillAndStroke ||
               v == ReplaceRule::ChannelScope::FillOnly ||
               v == ReplaceRule::ChannelScope::StrokeOnly;
    };
    if (!validOp(fillOp) || !validOp(strokeOp) || !validOpm(opm) || !validScope(scope)) {
        if (error) *error = "Invalid overprint or channel scope setting.";
        return false;
    }
    if (scope == ReplaceRule::ChannelScope::FillOnly &&
        strokeOp != ReplaceRule::OverprintChange::Preserve) {
        if (error) *error = "Stroke overprint cannot be modified when scope is Fill only.";
        return false;
    }
    if (scope == ReplaceRule::ChannelScope::StrokeOnly &&
        fillOp != ReplaceRule::OverprintChange::Preserve) {
        if (error) *error = "Fill overprint cannot be modified when scope is Stroke only.";
        return false;
    }
    return true;
}
} // namespace

std::optional<ReplaceRule> makeIntegratedCmykRule(
    const CmykComponents& source, const std::optional<CmykComponents>& target, float tolerance,
    ReplaceRule::OverprintChange fillOp, ReplaceRule::OverprintChange strokeOp,
    ReplaceRule::OpmChange opm, ReplaceRule::ChannelScope scope, std::string* error) {
    if (!validComponent(tolerance) || !std::all_of(source.begin(), source.end(), validComponent) ||
        (target && !std::all_of(target->begin(), target->end(), validComponent))) {
        if (error) *error = "Invalid CMYK component or tolerance.";
        return std::nullopt;
    }
    if (!validOverprintArgs(fillOp, strokeOp, opm, scope, error)) return std::nullopt;
    const bool colorChanged = target.has_value() && (*target != source);
    ReplaceRule rule;
    rule.mode = ReplaceRule::Mode::SetCmyk;
    rule.changeColor = colorChanged;
    rule.source.present = true;
    rule.source.kind = ColorSpaceKind::Cmyk;
    rule.source.comps.assign(source.begin(), source.end());
    rule.tolerance = tolerance;
    rule.deviceCmykOnly = true;
    const CmykComponents eff = target ? *target : source;
    std::copy(eff.begin(), eff.end(), rule.cmyk);
    rule.fillOverprint = fillOp;
    rule.strokeOverprint = strokeOp;
    rule.opm = opm;
    rule.channelScope = scope;
    if (isNoOpRule(rule)) {
        if (error) *error = "No colour or overprint change requested.";
        return std::nullopt;
    }
    return rule;
}

std::optional<ReplaceRule> makeIntegratedSpotRule(
    const InkComponent& source, const std::optional<float>& target,
    const SpotTintEligibility& context, ReplaceRule::OverprintChange fillOp,
    ReplaceRule::OverprintChange strokeOp, ReplaceRule::OpmChange opm,
    ReplaceRule::ChannelScope scope, std::string* error) {
    if (!validOverprintArgs(fillOp, strokeOp, opm, scope, error)) return std::nullopt;
    if (!validComponent(source.value) || (target && !validComponent(*target))) {
        if (error) *error = "Invalid spot tint value.";
        return std::nullopt;
    }
    const bool colorChanged = target.has_value() && std::fabs(*target - static_cast<float>(source.value)) > 1e-6f;
    ReplaceRule rule;
    rule.mode = ReplaceRule::Mode::SetSpotTint;
    rule.changeColor = colorChanged;
    rule.source.present = true;
    rule.source.kind = ColorSpaceKind::Separation;
    rule.source.colorants = {source.name};
    rule.source.comps = {static_cast<float>(source.value)};
    rule.spotTint = target ? *target : static_cast<float>(source.value);
    rule.spotSourceSha256 = context.sourceSha256;
    const auto ink = context.inks.find(source.name);
    if (ink != context.inks.end()) rule.spotDefinition = ink->second.definition;
    rule.fillOverprint = fillOp;
    rule.strokeOverprint = strokeOp;
    rule.opm = opm;
    rule.channelScope = scope;
    if (isNoOpRule(rule)) {
        if (error) *error = "No tint or overprint change requested.";
        return std::nullopt;
    }
    if (!spotTintRuleEligible(context, rule, error)) return std::nullopt;
    return rule;
}
} // namespace pdffix
