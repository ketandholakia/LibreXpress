// Separations > Merge into another ink: checks the request, asks, and adds it to the pending changes.
// What a merge does to the PDF is in core/InkMerge.cpp.

#include "MainWindow.h"

#include "CmykDisplay.h"
#include "SpotInkUse.h"
#include "ui/dialogs/MergeInkDialog.h"

#include <QMessageBox>

#include <algorithm>

namespace {
std::string utf8(const QString& text) { return text.toUtf8().toStdString(); }
}  // namespace

void MainWindow::mergeInk(const QString& ink) {
    using Dialog = librexpress::ui::MergeInkDialog;
    const auto ops = pdffix::pexport::makeWinFileOps();
    const std::string path = utf8(currentPath_), source = utf8(ink);
    const auto sourceCurrent = [&] {
        return replacementSource_ && utf8(currentPath_) == path &&
               pdffix::replacementSourceMatches(*ops, path, *replacementSource_);
    };
    if (referenceInTheWay()) return;
    if (replaceBusy_ || currentPath_.isEmpty()) {
        showStatusMessage(tr("Please wait for the current operation to finish."), 3000);
        return;
    }
    if (!sourceCurrent()) {
        showStatusMessage(tr("The original PDF changed. Open it again first."), 7000);
        return;
    }
    if (!pdffix::isMergeableInk(source)) {
        showStatusMessage(tr("%1 is a process or special ink and cannot be merged.").arg(ink), 6000);
        return;
    }
    for (const auto& [from, to] : inkMerges_.sourceToTarget)
        if (from == source || to == source) {
            showStatusMessage(tr("%1 is already part of a pending merge. Remove that merge first.").arg(ink), 7000);
            return;
        }
    pdffix::SpotInkReport found;
    std::string error;
    if (!pdffix::inspectSpotInks(path, &found, &error)) {
        showStatusMessage(QString::fromStdString(error), 7000);
        return;
    }
    if (!found.inks.count(source)) {
        showStatusMessage(tr("%1 is not a spot ink in the original PDF.").arg(ink), 7000);
        return;
    }

    const auto describe = [&](const std::string& name) {
        Dialog::Ink result{QString::fromStdString(name), {}};
        const auto& use = found.inks[name];
        if (!use.hasSolidCmyk) {  // known only from mixed colours: the colour of its row in Separations
            for (const auto& plane : page_.planes)
                if (plane.name == name) result.colour = QColor::fromRgbF(plane.rgb.r, plane.rgb.g, plane.rgb.b);
            return result;
        }
        const auto& c = use.solidCmyk;
        float rgb[3] = {(1 - c[0]) * (1 - c[3]), (1 - c[1]) * (1 - c[3]), (1 - c[2]) * (1 - c[3])};
        if (cmykDisplay_) cmykDisplay_->toRgb(c[0], c[1], c[2], c[3], rgb);
        result.colour = QColor::fromRgbF(std::clamp(rgb[0], 0.f, 1.f), std::clamp(rgb[1], 0.f, 1.f),
                                         std::clamp(rgb[2], 0.f, 1.f));
        return result;
    };
    std::vector<Dialog::Ink> targets;
    for (const auto& [name, use] : found.inks)
        if (name != source && pdffix::isMergeableInk(name) && !inkMerges_.sourceToTarget.count(name))
            targets.push_back(describe(name));
    if (targets.empty()) {
        showStatusMessage(tr("This PDF has no other spot ink to merge %1 into.").arg(ink), 7000);
        return;
    }

    Dialog dialog(describe(source), std::move(targets),
                  [path, source, pending = inkMerges_](const std::string& target, const pdffix::CancellationToken& cancel) {
                      auto request = pending;  // merges that are applied together are checked together
                      request.sourceToTarget[source] = target;
                      Dialog::Check check;
                      check.ok = pdffix::previewInkMerge(path, request, &check.report, &check.error, cancel);
                      return check;
                  },
                  this);
    if (dialog.exec() != QDialog::Accepted) return;
    if (!sourceCurrent()) {
        showStatusMessage(tr("The original PDF changed. Open it again first."), 7000);
        return;
    }
    const std::string target = utf8(dialog.target());
    const auto replaced = std::find_if(rules_.begin(), rules_.end(), [&](const pdffix::ReplaceRule& rule) {
        const auto& names = rule.source.colorants;
        return rule.mode != pdffix::ReplaceRule::Mode::SetSpotTint &&
               (rule.anySpot || (names.size() == 1 && (names[0] == source || names[0] == target)));
    });
    if (replaced != rules_.end()) {
        showStatusMessage(tr("A pending rule already replaces one of these inks. Remove that rule first."), 7000);
        return;
    }
    QStringList technical;
    for (const auto& name : {source, target})
        if (pdffix::isDielineSpot(name, activeProfile_)) technical << QString::fromStdString(name);
    if (!technical.isEmpty() &&
        QMessageBox::warning(this, tr("Merge a technical ink?"),
                             tr("Die-line in the current preflight profile: %1. After the merge, artwork and die-line "
                                "share one plate, and the cutter can no longer tell them apart.\n\nMerge anyway?")
                                 .arg(technical.join(QStringLiteral(", "))),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    inkMerges_.sourceToTarget[source] = target;
    refreshRuleList();
    showStatusMessage(tr("Merge added to the pending changes. After shows the result; File > Save changes this PDF."), 7000);
}

bool MainWindow::applyPendingMerges(const pdffix::InkMergeRequest& merges, const std::string& input,
                                    const std::string& output, const pdffix::pexport::FileStat* stamp,
                                    const pdffix::CancellationToken& cancel, QStringList* notes, std::string* error) {
    pdffix::InkMergeReport report;
    if (!pdffix::applyInkMerge(input, output, merges, cancel, pdffix::pexport::makeWinFileOps(), stamp, &report,
                               nullptr, error))
        return false;
    for (const auto& warning : report.warnings) *notes << QString::fromStdString(warning);
    return true;
}
