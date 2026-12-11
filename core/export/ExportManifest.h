// ExportManifest: versioned, machine-readable manifest for separation (plate) TIFF exports (Phase 8.3).
//
// The manifest is part of the export transaction: the job stages it alongside the plate files and it is published by
// the same commit, so a published manifest never describes a failed or cancelled run (the job never reaches the
// manifest step unless every file was exported AND verified). It is written with the project's own dependency-free
// JSON style (as PreflightProfile) - no new dependency. Names and inks are JSON-escaped exactly; file names are the
// planned (already Windows-safe) names, ink names are the EXACT PDF colorant names.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "export/ExportPlanner.h"
#include "export/ExportTypes.h"

namespace pdffix::pexport {

struct ManifestPage {
    int pageIndex = 0;              // 0-based index in the document
    int originalPageNumber = 0;     // 1-based PDF page number
    bool blank = false;             // ink absent on this page and the blank policy wrote a blank plate
    std::string effectiveBox;       // PageBox actually used (after fallback reporting)
    double widthPt = 0, heightPt = 0;
    std::uint32_t widthPx = 0, heightPx = 0;
};

struct ManifestFile {
    std::string fileName;           // staged and published name (".tif")
    std::string inkName;            // EXACT original ink name ("" never occurs for plates)
    std::string inkKind;            // "Process" with channel letter, or the advisory category
    std::string processChannel;     // "C" / "M" / "Y" / "K" / ""
    std::string container;          // "Classic" / "BigTIFF"
    std::string compression;        // toString(TiffCompression)
    int bitsPerSample = 8;
    std::string photometric;        // "BlackIsZero" / "WhiteIsZero" (plates)
    std::string polarity;           // "Positive" / "Negative"
    bool mirrorHorizontal = false, mirrorVertical = false;
    int thresholdPercent = 0;       // 1-bit only
    std::string renderingStrategy;  // resolved strategy used
    std::uint64_t sizeBytes = 0;
    std::string sha256;             // SHA-256 of the staged (published) file bytes
    std::vector<ManifestPage> pages;
};

struct ManifestInk {
    std::string name;               // exact colorant name
    std::string channel;            // "Cyan"/"Magenta"/"Yellow"/"Black" for process inks, else ""
    std::string category;           // advisory classification
    std::string selection;          // whether this ink was exported
    std::vector<std::string> pagePresence;  // "p<N>:<Presence>" per exported page (deterministic order)
};

struct ExportManifest {
    int schemaVersion = 1;
    std::string generator = "LibreXpress print export";  // phase recorded in the JSON output
    SourceIdentity source;          // snapshot identity (kind, sha256, size, generation, preview revision)
    std::string requestedScope;     // human description of the page scope
    double dpi = 0;
    std::string pageBox;            // requested box kind
    bool antialias = true;
    std::string renderingStrategy;
    std::string missingInkPolicy;
    bool separationAntialias = true;
    std::vector<ManifestInk> inks;
    std::vector<ManifestFile> files;
    std::vector<std::string> warnings;   // plan + backend issues (message text, prefixed by severity and code)
    std::vector<std::string> limitations;
};

/** The canonical manifest file name for an export ("Job_manifest.json" for base name "Job"). */
std::string manifestFileNameFor(const std::string& sanitizedBase);

/** Serialises the manifest. Deterministic: same manifest content => identical bytes (no timestamps inside). */
std::string manifestJson(const ExportManifest& m);

}  // namespace pdffix::pexport
