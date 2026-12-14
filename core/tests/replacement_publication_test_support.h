#pragma once

#include "export/ExportFileOps.h"

namespace pdffix::testing {

// The competing writer runs at the real commit call, after all prechecks.
struct RacingReplacementOps : pexport::IFileOps {
    std::shared_ptr<IFileOps> base = pexport::makeWinFileOps();
    bool raced = false;
    pexport::FsResult createDirectoryExclusive(const std::string& p) override { return base->createDirectoryExclusive(p); }
    pexport::FsResult createFileExclusive(const std::string& p, const std::string& s) override {
        return base->createFileExclusive(p, s);
    }
    pexport::FsResult moveNoReplace(const std::string& from, const std::string& to) override {
        const auto created = base->createFileExclusive(to, "competing writer");
        raced = created.ok;
        if (!created.ok) return created;
        return base->moveNoReplace(from, to);
    }
    pexport::FsResult removeFile(const std::string& p) override { return base->removeFile(p); }
    pexport::FsResult removeDirectory(const std::string& p) override { return base->removeDirectory(p); }
    pexport::FsResult stat(const std::string& p, pexport::FileStat* out) override { return base->stat(p, out); }
    pexport::FsResult listDirectory(const std::string& p, std::vector<std::string>* out) override {
        return base->listDirectory(p, out);
    }
    pexport::FsResult readSmallFile(const std::string& p, std::string* out) override { return base->readSmallFile(p, out); }
    pexport::FsResult freeSpace(const std::string& p, uint64_t* out) override { return base->freeSpace(p, out); }
    pexport::FsResult copyNewFileHashed(const std::string& p, const std::string& dst, const CancellationToken& cancel,
                                       pexport::CopyResult* out) override {
        return base->copyNewFileHashed(p, dst, cancel, out);
    }
    pexport::FsResult hashFile(const std::string& p, const CancellationToken& cancel, std::string* hash,
                              uint64_t* bytes) override {
        return base->hashFile(p, cancel, hash, bytes);
    }
};

} // namespace pdffix::testing
