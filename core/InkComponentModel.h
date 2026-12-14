#pragma once
#include "ObjectProperties.h"

namespace pdffix {
enum class InkValueState {
    Known, Zero, Absent, Mixed, MixedPresence, Unknown, Unsupported, NotApplicable
};
enum class InkComponentKind { Process, Named, SpecialAll, SpecialNone, Native };
enum class InkSwatchProvenance { Unavailable, IccProcessIdentification, AlternateIdentification };
struct InkComponent {
    std::string name;
    int index = -1; // native component position, -1 for inventory-only row
    uint64_t spaceIdentity = 0;
    InkComponentKind kind = InkComponentKind::Native;
    InkValueState state = InkValueState::Unknown;
    double value = 0; // unrounded native value; meaningless unless Known/Zero
    bool percentage = false;
    int processIndex = -1;
    int presentCount = 0;
    std::string reason;
    bool inInventory = false;
    bool hasIdentificationRgb = false;
    RgbF identificationRgb;
    InkSwatchProvenance swatchProvenance = InkSwatchProvenance::Unavailable;
};
struct InkInventoryEntry {
    std::string name;
    int processIndex = -1;
    bool hasDisplayRgb = false;
    RgbF displayRgb;
};
// Adapter over cached PageSeparation::planes; never scans a document.
struct InkInspectionInventory {
    std::string scope = "Current page cached rendered inks (may be partial; not document-wide)";
    int pageIndex = -1; // unknown for synthetic snapshots; real adapter supplies it
    std::vector<InkInventoryEntry> inks;
};
InkInspectionInventory inkInventoryFromPage(const PageSeparation& page);

struct InkChannelInspection {
    ColorRole channel = ColorRole::Fill;
    ObservedSpaceClass space = ObservedSpaceClass::Unknown;
    uint64_t spaceIdentity = 0;
    std::string description, explanation;
    int selectionCount = 0, applicableCount = 0;
    bool mixedSpaces = false;
    std::vector<InkComponent> components; // ordered native components first
    Property<double> processSum; // percent; no spot/alternate contribution
    Property<bool> overprint;
    Property<int> opm;
    bool hasDeviceCmykPreview = false;
    float previewCmyk[4] = {};
};
struct InkSelectionInspection {
    PropertyContext context;
    std::vector<int> observationIds;
    InkChannelInspection fill, stroke;
};

// Reuses OE-1 validation; stale/duplicate/truncated/empty inputs fail closed.
bool inspectInkComponents(const PageObjects& page, const PropertyContext& current,
                          const PropertySelection& selection,
                          const InkInspectionInventory& inventory, bool showAll,
                          InkSelectionInspection* out, bool ignoreUnpaintedChannels = false);
const char* inkValueStateName(InkValueState state);
const char* observedSpaceName(ObservedSpaceClass space);
} // namespace pdffix
