#pragma once
// Phase 7.0 SPIKE (experimental, not part of the product): object scanner with image identity.
#include <string>
#include <vector>

#include "ObjectModel.h"

struct fz_context;
struct fz_document;

namespace pdffix::p7exp {

enum class RunMode {
    Control,  // fz_run_page, exactly as the production scanner runs a page
    Wrapped   // Option A: own page run with wrapped op_Do_image / op_BI / op_Do_form / push_resources
};

/** What the wrapped processor learned about one image paint that reached the device. */
struct ImageIdentity {
    int seq = -1;               // paint-order index of the fill_image/fill_image_mask callback (recorded or not)
    int objectId = -1;          // PageObject::id when the scanner recorded it, else -1
    bool recorded = false;
    std::string dropReason;     // why the scanner did not record it ("" if recorded)
    int deviceKind = 0;         // 0 fill_image, 1 fill_image_mask, 2 clip_image_mask
    std::string origin;         // XObject | Inline | Unknown
    std::string key;            // x<xref> | i:<container>:<ordinal> | unattributed
    int xref = 0;
    std::string name;           // resource name used by Do ("" for inline / AP)
    std::string container;      // key of the innermost content container
    std::vector<int> formPath;  // enclosing Form XObject xrefs, outermost first
    bool pointerMatched = false;  // callback fz_image* == the image handed to the operator
    // Metadata, each "Unavailable(<reason>)" when it could not be read.
    std::string filters;        // "|"-separated, "" = no /Filter, or Unavailable(...)
    std::string encoding;       // fz_image_type_name of the retained compressed buffer
    std::string mask;           // None | Stencil | ExplicitMask | ColorKey | SoftMask | SoftMaskInData | Unknown(...)
    std::string flags;          // e.g. "interpolate,decode,intent,opi,alternates"
    int widthPx = 0, heightPx = 0, bpc = 0;
    double ctm[6] = {0, 0, 0, 0, 0, 0};  // device CTM given to the callback (image unit square -> page pt)
};

/** One wrapped operator invocation with the device callbacks it produced. */
struct OpEvent {
    std::string op;             // Do_image | BI | Do_form
    std::string name;
    int xref = 0;
    int depth = 0;
    int fillImage = 0, fillMask = 0, clipOwn = 0, clipOfMask = 0;
    int otherImageCallbacks = 0;  // callbacks whose fz_image* matched neither the image nor its mask
};

struct PageScan {
    pdffix::PageObjects page;                 // same structure the production scanner returns
    std::vector<ImageIdentity> identities;    // recorded image objects, in object order
    std::vector<ImageIdentity> notRecorded;   // image callbacks the scanner did not record
    std::vector<ImageIdentity> clipUses;      // clip_image_mask callbacks (stencil+pattern / smask)
    std::vector<OpEvent> ops;                 // Wrapped mode only
    int unattributedCallbacks = 0;            // image callbacks with no pending operator
    int hiddenOps = 0;                        // operators that produced zero image callbacks
    int multiCallbackOps = 0;                 // operators that produced more than one image callback
    double seconds = 0;
    std::string error;
};

struct Options {
    RunMode mode = RunMode::Control;
    bool extractMetadata = true;  // Wrapped mode: read dictionaries / compressed-buffer info
};

/** Scans one page on the caller's context/document (the spike opens its own, ICC disabled). */
bool scanPage(fz_context* ctx, fz_document* doc, int pageIndex, const Options& opt, PageScan* out);

}  // namespace pdffix::p7exp
