// ExportFileOps: the file-system boundary of the export framework.
//
// Everything the source snapshot and the output transaction do to disk goes through IFileOps, so tests can inject
// rename errors, permission failures and "disk full" conditions (SIMULATED failures: Phase 8.1 has no genuine
// full-volume test; see docs/prepress/PHASE8_1_NOTES.md). The real implementation uses Win32 and Unicode paths with
// the \\?\ long-path prefix; callers pass UTF-8 absolute paths.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Cancellation.h"

namespace pdffix::pexport {

struct FsResult {
    bool ok = true;
    unsigned long code = 0;  // Win32 error code (0 = none)
    std::string message;
    static FsResult success() { return {}; }
    static FsResult fail(unsigned long c, std::string m) { return {false, c, std::move(m)}; }
};

// Win32 codes used by the framework and by fault injection.
constexpr unsigned long kErrFileExists = 80;        // ERROR_FILE_EXISTS
constexpr unsigned long kErrAlreadyExists = 183;    // ERROR_ALREADY_EXISTS
constexpr unsigned long kErrAccessDenied = 5;       // ERROR_ACCESS_DENIED
constexpr unsigned long kErrDiskFull = 112;         // ERROR_DISK_FULL
constexpr unsigned long kErrCancelled = 1223;       // ERROR_CANCELLED
constexpr unsigned long kErrFileNotFound = 2;       // ERROR_FILE_NOT_FOUND

struct FileStat {
    std::uint64_t size = 0;
    std::uint64_t mtime100ns = 0;   // FILETIME of last write
    std::uint64_t volumeSerial = 0;
    std::uint64_t fileIndex = 0;    // together with volumeSerial identifies the file
    bool isDirectory = false;
    bool sameFile(const FileStat& o) const { return volumeSerial == o.volumeSerial && fileIndex == o.fileIndex && size == o.size; }
};

struct CopyResult {
    std::uint64_t bytes = 0;
    std::string sha256;
};

class IFileOps {
public:
    virtual ~IFileOps() = default;
    virtual FsResult createDirectoryExclusive(const std::string& path) = 0;  // fails if anything has the name
    virtual FsResult createFileExclusive(const std::string& path, const std::string& content) = 0;  // CREATE_NEW
    virtual FsResult moveNoReplace(const std::string& from, const std::string& to) = 0;  // never replaces an existing target
    virtual FsResult removeFile(const std::string& path) = 0;
    virtual FsResult removeDirectory(const std::string& path) = 0;  // empty directories only
    virtual FsResult stat(const std::string& path, FileStat* out) = 0;   // fails with kErrFileNotFound if missing
    virtual FsResult listDirectory(const std::string& path, std::vector<std::string>* names) = 0;  // names only
    virtual FsResult readSmallFile(const std::string& path, std::string* content) = 0;  // <= 64 KiB
    virtual FsResult freeSpace(const std::string& folder, std::uint64_t* bytes) = 0;
    /** Streams src (shared read) into a NEW file dst, hashing while copying; polls token between chunks. */
    virtual FsResult copyNewFileHashed(const std::string& src, const std::string& dst, const CancellationToken& token, CopyResult* out) = 0;
    /** Hashes an existing file (used to re-verify a snapshot). */
    virtual FsResult hashFile(const std::string& path, const CancellationToken& token, std::string* sha256, std::uint64_t* bytes) = 0;
};

/** The production implementation. Stateless and thread-safe. */
std::shared_ptr<IFileOps> makeWinFileOps();

/** Process identity helpers for owner markers. */
unsigned long currentProcessId();
std::uint64_t processStartTime100ns(unsigned long pid);  // 0 if unavailable
bool processIsAlive(unsigned long pid, std::uint64_t startTime100ns);  // false if exited or the pid was reused

std::string joinPath(const std::string& folder, const std::string& name);  // folder + '\\' + name
bool samePathCaseInsensitive(const std::string& a, const std::string& b);   // textual, after slash normalisation

/** UTF-8 path -> absolute, normalised, \\?\-prefixed wide path usable with any Win32 W API (long-path safe). */
std::wstring winLongPath(const std::string& utf8);
std::wstring utf8ToWide(const std::string& utf8);  // CP_UTF8 -> UTF-16
bool pathExists(const std::string& utf8Path);                 // file or directory (long-path safe)
bool deleteFileBestEffort(const std::string& utf8Path);       // true if the file is gone afterwards (missing counts as gone)
std::string wideToUtf8(const std::wstring& wide);

}  // namespace pdffix::pexport
