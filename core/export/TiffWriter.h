// TiffWriter: production libtiff wrapper (Phase 8.2 Stage H; 8-bit + 1-bit plate data in Phase 8.3). libtiff headers stay private to TiffWriter.cpp.
//
// Compiled only when libtiff was provisioned (PDFFIX_HAVE_LIBTIFF, see scripts/provision_libtiff.bat and
// docs/prepress/PHASE8_2_DEPENDENCIES.md). Without it `tiffAvailable()` is false and every factory returns an error status.
//
// Guarantees
//   * The file is created with CREATE_NEW (never overwrites) through our own Win32 I/O callbacks: Unicode and long paths work and
//     every write/flush error is observed and reported, not swallowed by libtiff.
//   * Strip based streaming: rows are buffered into one strip (~256 KiB raw) at a time; memory does not depend on the image size.
//   * Classic TIFF or BigTIFF as resolved by the planner (never Auto here). Classic overflow (>4 GiB offsets) is an error from libtiff and
//     is reported as tiff.offset_overflow; the planner is expected to prevent it.
//   * Tags are written per colour mode only: CMYK = Photometric Separated + InkSet CMYK; RGB = Photometric RGB; Gray and Plates =
//     MinIsBlack or MinIsWhite. 8-bit samples, or genuine packed 1-bit samples (BitsPerSample=1, one bit per pixel, rows padded to a
//     whole byte, bit 7 = leftmost pixel in the row buffer). The row buffer's MSB-first packing is declared as FillOrder 1
//     (MSB2LSB) for every 1-bit codec except CCITT G4: libtiff's fax encoder emits the T.6 stream and then reverses the bits of
//     the compressed strip for FillOrder 2, so G4 files are tagged FillOrder 2 (LSB2MSB) to match the bytes actually written
//     (verified by an independent MuPDF fax decode in tiff_separation_export_test). Compression must match the bit depth (G4
//     only for 1-bit, predictors only for 8-bit) and is validated in begin(). No alpha/ExtraSamples. ICC profile tag only when
//     the caller supplies a profile (embedding policy decided upstream).
//   * ImageDescription = "Ink: <original ink name>" when one is given (plates), optionally followed by " | <description>"
//     (e.g. the 1-bit threshold rule). The original ink name is never sanitised here.
//   * finish() = write last directory, TIFFFlush, FlushFileBuffers, close; any failure is an error and the caller must NOT publish.
//
// Test hooks (TiffWriteFaults) SIMULATE write/finalisation failures; they are not real device failures.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "export/ExportInterfaces.h"

namespace pdffix::pexport {

bool tiffAvailable();            // libtiff compiled in
bool tiffCompressionAvailable(TiffCompression compression);  // queried from the linked libtiff build
std::string tiffLibraryVersion();  // e.g. "LIBTIFF, Version 4.7.2" (empty when unavailable)

struct TiffWriteFaults {
    /** Called before every raw file write with (bytes written so far, length of this write); return true to FAIL it (simulated disk full). */
    std::function<bool(std::uint64_t, std::size_t)> failWrite;
    /** Return true to fail the final flush (FlushFileBuffers) -- simulated finalisation failure. */
    std::function<bool()> failFlush;
};

std::unique_ptr<ITiffWriter> makeTiffWriter(const TiffWriteFaults& faults = {});

// ---- independent-of-the-writer read-back (still libtiff; tests add an independent decoder) -----------------------------
struct TiffPageReadback {
    std::uint32_t width = 0, height = 0;
    int bitsPerSample = 0, samplesPerPixel = 0, photometric = -1, compression = 0, planar = 0, orientation = 0;
    std::uint32_t rowsPerStrip = 0;
    int fillOrder = 1;
    int predictor = 1, inkSet = 0, resolutionUnit = 0, subFileType = 0;
    int extraSamples = 0;
    double xres = 0, yres = 0;
    int pageNumber = -1, pageTotal = -1;
    std::string pageName, description, software;
    std::uint64_t iccProfileBytes = 0;
    std::string iccSha256;
    std::string sampleSha256;     // SHA-256 of the DECODED rows, top to bottom
    std::uint64_t decodedBytes = 0;
};
struct TiffReadback {
    bool bigTiff = false;
    std::vector<TiffPageReadback> pages;
};

/** Opens `path`, walks every directory, decodes every strip and hashes the samples. Fails on any decode error or truncation. */
BackendStatus readTiffBack(const std::string& utf8Path, TiffReadback* out, const CancellationToken& token);

}  // namespace pdffix::pexport
