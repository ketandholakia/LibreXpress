#include "export/TiffWriter.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "export/ExportFileOps.h"
#include "export/Sha256.h"

#if defined(PDFFIX_HAVE_LIBTIFF) && PDFFIX_HAVE_LIBTIFF

#include <tiffio.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace pdffix::pexport {
namespace {

constexpr std::size_t kStripTargetBytes = 256 * 1024;  // keep equal to the planner's strip target

// ---- our own file I/O: CREATE_NEW, long/Unicode paths, observable write/flush errors -----------------------------------
struct FileIo {
    HANDLE h = INVALID_HANDLE_VALUE;
    std::uint64_t written = 0;
    DWORD lastError = 0;
    bool failed = false;
    const TiffWriteFaults* faults = nullptr;
    std::string message;  // last libtiff error text
    int warnings = 0;
};

tmsize_t ioRead(thandle_t c, void* buf, tmsize_t n) {
    auto* io = static_cast<FileIo*>(c);
    DWORD got = 0;
    if (!ReadFile(io->h, buf, static_cast<DWORD>(std::min<tmsize_t>(n, 1 << 30)), &got, nullptr)) return -1;
    return static_cast<tmsize_t>(got);
}
tmsize_t ioWrite(thandle_t c, void* buf, tmsize_t n) {
    auto* io = static_cast<FileIo*>(c);
    const char* p = static_cast<const char*>(buf);
    tmsize_t done = 0;
    while (done < n) {
        const DWORD chunk = static_cast<DWORD>(std::min<tmsize_t>(n - done, 1 << 28));
        if (io->faults && io->faults->failWrite && io->faults->failWrite(io->written, chunk)) {
            io->failed = true; io->lastError = ERROR_DISK_FULL;  // SIMULATED
            return -1;
        }
        DWORD w = 0;
        if (!WriteFile(io->h, p + done, chunk, &w, nullptr) || w != chunk) {
            io->failed = true; io->lastError = GetLastError();
            return -1;
        }
        done += w; io->written += w;
    }
    return n;
}
uint64_t ioSeek(thandle_t c, uint64_t off, int whence) {
    auto* io = static_cast<FileIo*>(c);
    LARGE_INTEGER li; li.QuadPart = static_cast<LONGLONG>(off);
    LARGE_INTEGER np{};
    const DWORD m = whence == SEEK_SET ? FILE_BEGIN : whence == SEEK_CUR ? FILE_CURRENT : FILE_END;
    if (!SetFilePointerEx(io->h, li, &np, m)) return static_cast<uint64_t>(-1);
    return static_cast<uint64_t>(np.QuadPart);
}
int ioClose(thandle_t c) {
    auto* io = static_cast<FileIo*>(c);
    if (io->h != INVALID_HANDLE_VALUE) { CloseHandle(io->h); io->h = INVALID_HANDLE_VALUE; }
    return 0;
}
uint64_t ioSize(thandle_t c) {
    LARGE_INTEGER s{};
    return GetFileSizeEx(static_cast<FileIo*>(c)->h, &s) ? static_cast<uint64_t>(s.QuadPart) : 0;
}
int ioMap(thandle_t, void**, toff_t*) { return 0; }
void ioUnmap(thandle_t, void*, toff_t) {}

int errHandler(TIFF*, void* user, const char* module, const char* fmt, va_list ap) {
    auto* io = static_cast<FileIo*>(user);
    char buf[512];
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    io->message = std::string(module ? module : "libtiff") + ": " + buf;
    return 1;
}
int warnHandler(TIFF*, void* user, const char*, const char*, va_list) {
    ++static_cast<FileIo*>(user)->warnings;
    return 1;
}

int compressionTag(TiffCompression c) {
    switch (c) {
        case TiffCompression::None: return COMPRESSION_NONE;
        case TiffCompression::Lzw: case TiffCompression::LzwPredictor: return COMPRESSION_LZW;
        case TiffCompression::Deflate: case TiffCompression::DeflatePredictor: return COMPRESSION_ADOBE_DEFLATE;
        case TiffCompression::PackBits: return COMPRESSION_PACKBITS;
        case TiffCompression::CcittG4: return COMPRESSION_CCITTFAX4;
        default: return -1;
    }
}
bool usesPredictor(TiffCompression c) { return c == TiffCompression::LzwPredictor || c == TiffCompression::DeflatePredictor; }

/** Reads a defaulted SHORT tag through the runtime tag id (used for tags with no dedicated local above). */
std::uint16_t defaultedU16(TIFF* t, int tag, std::uint16_t def) {
    std::uint16_t v = def;
    TIFFGetFieldDefaulted(t, static_cast<std::uint32_t>(tag), &v);
    return v;
}

class Writer final : public ITiffWriter {
public:
    explicit Writer(TiffWriteFaults f) : faults_(std::move(f)) {}
    ~Writer() override { abort(); }

    BackendStatus begin(const std::string& path, const TiffFileSpec& spec) override {
        if (tif_ || finished_) return BackendStatus::failed("tiff.state", "The writer is already open.");
        spec_ = spec;
        if (spec.container == TiffContainer::Auto) return BackendStatus::failed("tiff.container", "The container must be resolved to Classic or BigTIFF.");
        if (spec.bitsPerSample != 8 && spec.bitsPerSample != 1) return BackendStatus::failed("tiff.unsupported", "Only 8-bit and 1-bit samples are supported.");
        if (spec.bitsPerSample == 1 && spec.colorMode != TiffColorMode::Plates && spec.colorMode != TiffColorMode::Gray)
            return BackendStatus::failed("tiff.unsupported", "1-bit output is only supported for Gray and Plates.");
        const int wantSpp = spec.colorMode == TiffColorMode::CompositeCmyk ? 4 : spec.colorMode == TiffColorMode::CompositeRgb ? 3 : 1;
        if (spec.samplesPerPixel != wantSpp) return BackendStatus::failed("tiff.spp", "Samples per pixel do not match the colour mode.");
        if (spec.bitsPerSample == 1 && spec.compression == TiffCompression::LzwPredictor)
            return BackendStatus::failed("tiff.predictor_bitdepth", "A horizontal predictor is only valid for 8-bit samples.");
        if (spec.bitsPerSample == 1 && spec.compression == TiffCompression::DeflatePredictor)
            return BackendStatus::failed("tiff.predictor_bitdepth", "A horizontal predictor is only valid for 8-bit samples.");
        if (spec.bitsPerSample == 8 && spec.compression == TiffCompression::CcittG4)
            return BackendStatus::failed("tiff.compression_bitdepth", "CCITT Group 4 is only valid for 1-bit data.");
        if (compressionTag(spec.compression) < 0) return BackendStatus::failed("tiff.compression_unavailable", std::string("Compression ") + toString(spec.compression) + " is not available in this build.");

        io_.faults = &faults_;
        io_.h = CreateFileW(winLongPath(path).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (io_.h == INVALID_HANDLE_VALUE) {
            const DWORD e = GetLastError();
            return BackendStatus::failed(e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS ? "tiff.exists" : "tiff.create",
                                         "Cannot create the TIFF file (Win32 error " + std::to_string(e) + ").");
        }
        path_ = path;
        TIFFOpenOptions* o = TIFFOpenOptionsAlloc();
        TIFFOpenOptionsSetErrorHandlerExtR(o, errHandler, &io_);
        TIFFOpenOptionsSetWarningHandlerExtR(o, warnHandler, &io_);
        tif_ = TIFFClientOpenExt(path.c_str(), spec.container == TiffContainer::BigTiff ? "w8l" : "wl", &io_, ioRead, ioWrite, ioSeek, ioClose, ioSize, ioMap, ioUnmap, o);
        TIFFOpenOptionsFree(o);
        if (!tif_) {
            ioClose(&io_);
            return BackendStatus::failed("tiff.open", io_.message.empty() ? "libtiff could not open the output file." : io_.message);
        }
        return BackendStatus::ok();
    }

    BackendStatus beginPage(const TiffPageSpec& p) override {
        if (!tif_ || inPage_) return BackendStatus::failed("tiff.state", "beginPage called in the wrong state.");
        if (p.widthPx == 0 || p.heightPx == 0) return BackendStatus::failed("tiff.size", "A page must have positive dimensions.");
        page_ = p;
        rowBytes_ = spec_.bitsPerSample == 1
            ? (static_cast<std::size_t>(p.widthPx) + 7) / 8
            : static_cast<std::size_t>(p.widthPx) * static_cast<std::size_t>(spec_.samplesPerPixel);
        rowsPerStrip_ = static_cast<std::uint32_t>(std::clamp<std::size_t>(kStripTargetBytes / std::max<std::size_t>(rowBytes_, 1), 1, p.heightPx));
        try {
            strip_.assign(rowBytes_ * rowsPerStrip_, 0);
        } catch (const std::bad_alloc&) {
            return BackendStatus::failed("tiff.out_of_memory", "Out of memory allocating TIFF strip buffer.");
        }
        stripFill_ = 0; rowsWritten_ = 0; stripIndex_ = 0;
        hasher_ = std::make_unique<Sha256>();

        TIFFSetField(tif_, TIFFTAG_IMAGEWIDTH, p.widthPx);
        TIFFSetField(tif_, TIFFTAG_IMAGELENGTH, p.heightPx);
        TIFFSetField(tif_, TIFFTAG_BITSPERSAMPLE, static_cast<std::uint16_t>(spec_.bitsPerSample));
        TIFFSetField(tif_, TIFFTAG_SAMPLESPERPIXEL, static_cast<std::uint16_t>(spec_.samplesPerPixel));
        int photo = PHOTOMETRIC_MINISBLACK;
        switch (spec_.colorMode) {
            case TiffColorMode::CompositeCmyk: photo = PHOTOMETRIC_SEPARATED; break;
            case TiffColorMode::CompositeRgb: photo = PHOTOMETRIC_RGB; break;
            default: photo = spec_.photometric == Photometric::MinIsWhite ? PHOTOMETRIC_MINISWHITE : PHOTOMETRIC_MINISBLACK; break;
        }
        TIFFSetField(tif_, TIFFTAG_PHOTOMETRIC, photo);
        TIFFSetField(tif_, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif_, TIFFTAG_COMPRESSION, compressionTag(spec_.compression));
        if (usesPredictor(spec_.compression) && spec_.bitsPerSample == 8) TIFFSetField(tif_, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL);
        if (spec_.bitsPerSample == 1) {
            // FillOrder 1 (MSB first, bit 7 = leftmost pixel) for byte-oriented 1-bit codecs. CCITT G4 is the one
            // exception: libtiff's fax ENCODER emits the T.6 bit stream LSB-first (the fax convention) and does not
            // honour the tag on write, so the stream is only spec-consistent when the file declares FillOrder 2
            // (measured against the independent T.6 decoder in tiff_separation_export_test; a FillOrder 1 tag made
            // spec-conformant readers mirror each byte).
            TIFFSetField(tif_, TIFFTAG_FILLORDER,
                         spec_.compression == TiffCompression::CcittG4 ? FILLORDER_LSB2MSB : FILLORDER_MSB2LSB);
        }
        if (!p.inkName.empty() || !p.description.empty()) {
            std::string desc;
            if (!p.inkName.empty()) desc = "Ink: " + p.inkName;
            if (!p.description.empty()) desc += (desc.empty() ? "" : " | ") + p.description;
            TIFFSetField(tif_, TIFFTAG_IMAGEDESCRIPTION, desc.c_str());
        }
        if (spec_.compression == TiffCompression::Deflate || spec_.compression == TiffCompression::DeflatePredictor)
            TIFFSetField(tif_, TIFFTAG_ZIPQUALITY, 6);
        TIFFSetField(tif_, TIFFTAG_ROWSPERSTRIP, rowsPerStrip_);
        TIFFSetField(tif_, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
        TIFFSetField(tif_, TIFFTAG_XRESOLUTION, p.dpi);
        TIFFSetField(tif_, TIFFTAG_YRESOLUTION, p.dpi);
        TIFFSetField(tif_, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH);
        if (spec_.colorMode == TiffColorMode::CompositeCmyk) TIFFSetField(tif_, TIFFTAG_INKSET, INKSET_CMYK);
        if (spec_.multiPage) {
            TIFFSetField(tif_, TIFFTAG_SUBFILETYPE, FILETYPE_PAGE);
            if (p.pageTotal > 0) TIFFSetField(tif_, TIFFTAG_PAGENUMBER, static_cast<uint16_t>(p.pageNumber), static_cast<uint16_t>(p.pageTotal));
        }
        if (!p.pageName.empty()) TIFFSetField(tif_, TIFFTAG_PAGENAME, p.pageName.c_str());
        if (!spec_.software.empty()) TIFFSetField(tif_, TIFFTAG_SOFTWARE, spec_.software.c_str());
        if (!p.iccProfile.empty()) TIFFSetField(tif_, TIFFTAG_ICCPROFILE, static_cast<uint32_t>(p.iccProfile.size()), p.iccProfile.data());
        inPage_ = true;
        return BackendStatus::ok();
    }

    BackendStatus writeRows(const std::uint8_t* rows, int rowCount, size_t rowBytes) override {
        if (!tif_ || !inPage_) return BackendStatus::failed("tiff.state", "writeRows called outside a page.");
        if (rowBytes != rowBytes_) return BackendStatus::failed("tiff.row_bytes", "Row size does not match the page width.");
        if (rowCount < 0 || rowsWritten_ + static_cast<std::uint32_t>(rowCount) > page_.heightPx) return BackendStatus::failed("tiff.too_many_rows", "More rows than the page height.");
        hasher_->update(rows, rowBytes_ * static_cast<std::size_t>(rowCount));
        int done = 0;
        while (done < rowCount) {
            const std::size_t room = rowsPerStrip_ - stripFill_;
            const std::size_t take = std::min<std::size_t>(room, static_cast<std::size_t>(rowCount - done));
            std::memcpy(strip_.data() + stripFill_ * rowBytes_, rows + static_cast<std::size_t>(done) * rowBytes_, take * rowBytes_);
            stripFill_ += take; done += static_cast<int>(take); rowsWritten_ += static_cast<std::uint32_t>(take);
            if (stripFill_ == rowsPerStrip_) {
                BackendStatus s = flushStrip();
                if (!s.isOk()) return s;
            }
        }
        return BackendStatus::ok();
    }

    BackendStatus endPage() override {
        if (!tif_ || !inPage_) return BackendStatus::failed("tiff.state", "endPage called outside a page.");
        if (rowsWritten_ != page_.heightPx) return BackendStatus::failed("tiff.rows_mismatch", "The page received " + std::to_string(rowsWritten_) + " of " + std::to_string(page_.heightPx) + " rows.");
        if (stripFill_ > 0) { BackendStatus s = flushStrip(); if (!s.isOk()) return s; }
        if (!TIFFWriteDirectory(tif_)) return fail("tiff.directory", "Writing the TIFF directory failed.");
        hashes_.push_back(hasher_->hexDigest());
        hasher_.reset();
        ++pagesDone_;
        inPage_ = false;
        return BackendStatus::ok();
    }

    BackendStatus finish() override {
        if (!tif_ || inPage_) return BackendStatus::failed("tiff.state", "finish called in the wrong state.");
        if (pagesDone_ == 0) { abort(); return BackendStatus::failed("tiff.no_pages", "No page was written."); }
        bool ok = TIFFFlush(tif_) != 0 && !io_.failed;
        bool flushOk = true;
        if (faults_.failFlush && faults_.failFlush()) { flushOk = false; io_.lastError = ERROR_WRITE_FAULT; }  // SIMULATED
        else if (io_.h != INVALID_HANDLE_VALUE && !FlushFileBuffers(io_.h)) { flushOk = false; io_.lastError = GetLastError(); }
        TIFF* t = tif_;
        tif_ = nullptr;
        TIFFClose(t);  // calls ioClose
        finished_ = true;
        if (!ok || io_.failed) return BackendStatus::failed(io_.lastError == ERROR_DISK_FULL ? "tiff.disk_full" : "tiff.finalize", "Finalising the TIFF file failed: " + (io_.message.empty() ? "write error " + std::to_string(io_.lastError) : io_.message));
        if (!flushOk) return BackendStatus::failed("tiff.flush", "Flushing the TIFF file to disk failed (Win32 error " + std::to_string(io_.lastError) + ").");
        if (io_.warnings > 0) return BackendStatus::failed("tiff.warnings", "libtiff reported warnings while writing; the file is not trusted.");
        return BackendStatus::ok();
    }

    void abort() override {
        if (tif_) {
            TIFF* t = tif_;
            tif_ = nullptr;
            TIFFClose(t);
        }
        if (io_.h != INVALID_HANDLE_VALUE) ioClose(&io_);
        inPage_ = false;
    }

    std::vector<std::string> pageSampleHashes() const override { return hashes_; }

private:
    BackendStatus fail(const char* code, const std::string& what) {
        std::string c = code;
        if (io_.lastError == ERROR_DISK_FULL) c = "tiff.disk_full";
        else if (io_.failed) c = "tiff.write";
        else if (io_.message.find("size exceeded") != std::string::npos) c = "tiff.offset_overflow";
        return BackendStatus::failed(c, what + (io_.message.empty() ? "" : " " + io_.message));
    }
    BackendStatus flushStrip() {
        const std::size_t bytes = stripFill_ * rowBytes_;
        const tmsize_t n = TIFFWriteEncodedStrip(tif_, stripIndex_, strip_.data(), static_cast<tmsize_t>(bytes));
        if (n < 0) return fail("tiff.encode", "Encoding strip " + std::to_string(stripIndex_) + " failed.");
        ++stripIndex_;
        stripFill_ = 0;
        return BackendStatus::ok();
    }

    TiffWriteFaults faults_;
    FileIo io_;
    TIFF* tif_ = nullptr;
    TiffFileSpec spec_;
    TiffPageSpec page_;
    std::string path_;
    bool inPage_ = false, finished_ = false;
    int pagesDone_ = 0;
    std::vector<std::uint8_t> strip_;
    std::size_t rowBytes_ = 0, stripFill_ = 0;
    std::uint32_t rowsPerStrip_ = 1, rowsWritten_ = 0, stripIndex_ = 0;
    std::unique_ptr<Sha256> hasher_;
    std::vector<std::string> hashes_;
};

}  // namespace

bool tiffAvailable() { return true; }
bool tiffCompressionAvailable(TiffCompression compression) {
    const int tag = compressionTag(compression);
    return tag >= 0 && TIFFIsCODECConfigured(static_cast<std::uint16_t>(tag)) != 0;
}
std::string tiffLibraryVersion() { return TIFFGetVersion(); }
std::unique_ptr<ITiffWriter> makeTiffWriter(const TiffWriteFaults& f) { return std::make_unique<Writer>(f); }

BackendStatus readTiffBack(const std::string& path, TiffReadback* out, const CancellationToken& token) {
    out->pages.clear();
    FileIo io;
    TIFFOpenOptions* o = TIFFOpenOptionsAlloc();
    TIFFOpenOptionsSetErrorHandlerExtR(o, errHandler, &io);
    TIFFOpenOptionsSetWarningHandlerExtR(o, warnHandler, &io);
    TIFF* t = TIFFOpenWExt(winLongPath(path).c_str(), "r", o);
    TIFFOpenOptionsFree(o);
    if (!t) return BackendStatus::failed("readback.open", io.message.empty() ? "libtiff could not open the file." : io.message);
    out->bigTiff = TIFFIsBigTIFF(t) != 0;
    BackendStatus result = BackendStatus::ok();
    std::vector<std::uint8_t> buf;
    do {
        if (token.isCancellationRequested()) { result = BackendStatus::cancelled(); break; }
        TiffPageReadback p;
        std::uint32_t w = 0, h = 0, rps = 0, sub = 0;
        std::uint16_t bps = 0, spp = 0, photo = 0, comp = 0, planar = 0, orient = 0, pred = 0, ink = 0, resu = 0;
        TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &w);
        TIFFGetField(t, TIFFTAG_IMAGELENGTH, &h);
        TIFFGetFieldDefaulted(t, TIFFTAG_BITSPERSAMPLE, &bps);
        TIFFGetFieldDefaulted(t, TIFFTAG_SAMPLESPERPIXEL, &spp);
        TIFFGetField(t, TIFFTAG_PHOTOMETRIC, &photo);
        TIFFGetFieldDefaulted(t, TIFFTAG_COMPRESSION, &comp);
        TIFFGetFieldDefaulted(t, TIFFTAG_PLANARCONFIG, &planar);
        TIFFGetFieldDefaulted(t, TIFFTAG_ROWSPERSTRIP, &rps);
        TIFFGetFieldDefaulted(t, TIFFTAG_ORIENTATION, &orient);
        if (comp == COMPRESSION_LZW || comp == COMPRESSION_ADOBE_DEFLATE || comp == COMPRESSION_DEFLATE) TIFFGetFieldDefaulted(t, TIFFTAG_PREDICTOR, &pred);  // other codecs have no predictor plugin
        if (TIFFGetField(t, TIFFTAG_INKSET, &ink)) p.inkSet = ink;
        TIFFGetFieldDefaulted(t, TIFFTAG_RESOLUTIONUNIT, &resu);
        if (TIFFGetField(t, TIFFTAG_SUBFILETYPE, &sub)) p.subFileType = static_cast<int>(sub);
        float xr = 0, yr = 0;
        TIFFGetField(t, TIFFTAG_XRESOLUTION, &xr);
        TIFFGetField(t, TIFFTAG_YRESOLUTION, &yr);
        p.width = w; p.height = h; p.bitsPerSample = bps; p.samplesPerPixel = spp; p.photometric = photo; p.compression = comp;
        p.planar = planar; p.orientation = orient; p.rowsPerStrip = rps; p.predictor = pred; p.resolutionUnit = resu; p.xres = xr; p.yres = yr;
        p.fillOrder = defaultedU16(t, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);  // 1 = MSB2LSB is the TIFF default when absent
        {
            std::uint16_t n = 0; const std::uint16_t* ex = nullptr;
            if (TIFFGetField(t, TIFFTAG_EXTRASAMPLES, &n, &ex)) p.extraSamples = n;
        }
        {
            std::uint16_t a = 0, b = 0;
            if (TIFFGetField(t, TIFFTAG_PAGENUMBER, &a, &b)) { p.pageNumber = a; p.pageTotal = b; }
            char* s = nullptr;
            if (TIFFGetField(t, TIFFTAG_PAGENAME, &s) && s) p.pageName = s;
            if (TIFFGetField(t, TIFFTAG_IMAGEDESCRIPTION, &s) && s) p.description = s;
            if (TIFFGetField(t, TIFFTAG_SOFTWARE, &s) && s) p.software = s;
            std::uint32_t n = 0; void* d = nullptr;
            if (TIFFGetField(t, TIFFTAG_ICCPROFILE, &n, &d) && d) { p.iccProfileBytes = n; p.iccSha256 = Sha256::hashHex(d, n); }
        }
        if (planar != PLANARCONFIG_CONTIG || (bps != 8 && bps != 1) || w == 0 || h == 0 || spp == 0) {
            result = BackendStatus::failed("readback.unsupported", "Unsupported or invalid TIFF layout in directory " + std::to_string(out->pages.size()) + ".");
            break;
        }
        const std::size_t rowBytes = bps == 1 ? (static_cast<std::size_t>(w) + 7) / 8 : static_cast<std::size_t>(w) * spp;
        const tmsize_t stripMax = TIFFStripSize(t);
        if (stripMax <= 0 || static_cast<std::uint64_t>(stripMax) > (512ULL << 20)) {
            result = BackendStatus::failed("readback.strip", "Invalid or oversized strip buffer (" + std::to_string(stripMax) + " bytes).");
            break;
        }
        try {
            buf.resize(static_cast<std::size_t>(stripMax));
        } catch (const std::bad_alloc&) {
            result = BackendStatus::failed("readback.out_of_memory", "Out of memory allocating readback strip buffer.");
            break;
        }
        Sha256 hasher;
        std::uint64_t total = 0;
        const std::uint32_t nStrips = TIFFNumberOfStrips(t);
        for (std::uint32_t s = 0; s < nStrips; ++s) {
            if ((s & 15) == 0 && token.isCancellationRequested()) { result = BackendStatus::cancelled(); break; }
            const tmsize_t n = TIFFReadEncodedStrip(t, s, buf.data(), static_cast<tmsize_t>(buf.size()));
            const std::uint32_t rows = std::min<std::uint32_t>(rps, h - s * rps);
            if (n < 0 || static_cast<std::size_t>(n) != static_cast<std::size_t>(rows) * rowBytes) {
                result = BackendStatus::failed("readback.decode", "Strip " + std::to_string(s) + " could not be decoded completely. " + io.message);
                break;
            }
            hasher.update(buf.data(), static_cast<std::size_t>(n));
            total += static_cast<std::uint64_t>(n);
        }
        if (!result.isOk()) break;
        p.sampleSha256 = hasher.hexDigest();
        p.decodedBytes = total;
        out->pages.push_back(std::move(p));
        if (out->pages.size() > 1000000) { result = BackendStatus::failed("readback.pages", "Too many directories."); break; }
    } while (TIFFReadDirectory(t));
    TIFFClose(t);
    if (result.isOk() && !io.message.empty()) result = BackendStatus::failed("readback.error", io.message);
    if (result.isOk() && io.warnings > 0) result = BackendStatus::failed("readback.warnings", "libtiff reported warnings while reading; the file is not trusted.");
    if (result.isOk() && out->pages.empty()) result = BackendStatus::failed("readback.empty", "The file has no image directory.");
    return result;
}

}  // namespace pdffix::pexport

#else  // ---- libtiff not provisioned: explicit, never silent -------------------------------------------------------------

namespace pdffix::pexport {
bool tiffAvailable() { return false; }
bool tiffCompressionAvailable(TiffCompression) { return false; }
std::string tiffLibraryVersion() { return {}; }
std::unique_ptr<ITiffWriter> makeTiffWriter(const TiffWriteFaults&) { return nullptr; }
BackendStatus readTiffBack(const std::string&, TiffReadback*, const CancellationToken&) {
    return BackendStatus::failed("tiff.unavailable", "This build has no libtiff (run scripts/provision_libtiff.bat).");
}
}  // namespace pdffix::pexport

#endif
