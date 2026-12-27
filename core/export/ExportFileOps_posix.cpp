// POSIX implementation of the export file-system boundary (ExportFileOps.h).
//
// The interface keeps the Win32 vocabulary (error codes, FILETIME stamps, "\\" in joinPath) because the framework and
// its tests were written against Windows. This file maps those concepts onto POSIX calls so the same code runs on Linux:
//   - Win32 error codes are produced from errno (ERROR_FILE_NOT_FOUND 2, ACCESS_DENIED 5, FILE_EXISTS 80, ...).
//   - mtime100ns is a FILETIME-style count: 100 ns ticks since 1601-01-01 UTC.
//   - volumeSerial / fileIndex are st_dev / st_ino.
//   - Paths are passed to the OS as UTF-8; the "wide" helpers return UTF-32 code points (wchar_t is 32 bits on Linux).
//   - joinPath uses '/' here, the native separator.
#if !defined(_WIN32)

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>

#include "export/ExportFileOps.h"
#include "export/ExportInk.h"  // foldCaseKey
#include "export/Sha256.h"

namespace pdffix::pexport {
namespace {

// Win32 codes that the framework reports, mapped from errno.
unsigned long codeFromErrno(int e) {
    switch (e) {
        case ENOENT:
        case ENOTDIR: return kErrFileNotFound;
        case EEXIST: return kErrFileExists;
        case EACCES:
        case EPERM:
        case EROFS: return kErrAccessDenied;
        case ENOSPC:
        case EDQUOT: return kErrDiskFull;
        case ECANCELED: return kErrCancelled;
        default: return static_cast<unsigned long>(e);
    }
}

FsResult errnoFail(const char* what, int e) {
    return FsResult::fail(codeFromErrno(e), std::string(what) + " failed (errno " + std::to_string(e) + ": " + std::strerror(e) + ")");
}

// Rebuilds a Win32-style "already exists" code for directories (ERROR_ALREADY_EXISTS), which differs from files.
FsResult mkdirFail(int e) {
    if (e == EEXIST) return FsResult::fail(kErrAlreadyExists, "CreateDirectory failed (the name already exists)");
    return errnoFail("CreateDirectory", e);
}

// Converts a Unix time (seconds + nanoseconds) to FILETIME ticks: 100 ns since 1601-01-01 UTC.
std::uint64_t filetimeFromUnix(const struct timespec& ts) {
    constexpr std::uint64_t kEpochDiff100ns = 116444736000000000ULL;  // 1601 -> 1970
    const std::uint64_t sec = static_cast<std::uint64_t>(ts.tv_sec);
    return sec * 10000000ULL + static_cast<std::uint64_t>(ts.tv_nsec) / 100ULL + kEpochDiff100ns;
}

// UTF-8 -> code points. Malformed bytes become U+FFFD.
std::wstring decodeUtf8(const std::string& s) {
    std::wstring out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::uint32_t cp = 0xFFFD;
        std::size_t len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c >> 5) == 0x6 && i + 1 < s.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
            len = 2;
        } else if ((c >> 4) == 0xE && i + 2 < s.size()) {
            cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) | (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
            len = 3;
        } else if ((c >> 3) == 0x1E && i + 3 < s.size()) {
            cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(s[i + 2]) & 0x3Fu) << 6) | (static_cast<unsigned char>(s[i + 3]) & 0x3Fu);
            len = 4;
        }
        out.push_back(static_cast<wchar_t>(cp));
        i += len;
    }
    return out;
}

std::string encodeUtf8(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (wchar_t wc : w) {
        std::uint32_t cp = static_cast<std::uint32_t>(wc);
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

// Absolute, normalised path (the POSIX analogue of the Win32 long-path form).
std::string absolutePath(const std::string& p) {
    if (p.empty() || p[0] == '/') return p;
    char buf[4096];
    if (!getcwd(buf, sizeof(buf))) return p;
    return std::string(buf) + "/" + p;
}

// Writes all of data to fd, retrying short writes. Returns 0 on success or an errno value.
int writeAll(int fd, const char* data, std::size_t n) {
    std::size_t done = 0;
    while (done < n) {
        const ssize_t w = ::write(fd, data + done, n - done);
        if (w < 0) {
            if (errno == EINTR) continue;
            return errno;
        }
        done += static_cast<std::size_t>(w);
    }
    return 0;
}

class PosixFileOps final : public IFileOps {
public:
    FsResult createDirectoryExclusive(const std::string& path) override {
        if (::mkdir(absolutePath(path).c_str(), 0777) != 0) return mkdirFail(errno);
        return FsResult::success();
    }
    FsResult createFileExclusive(const std::string& path, const std::string& content) override {
        const int fd = ::open(absolutePath(path).c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (fd < 0) return errnoFail("open(O_EXCL)", errno);
        const int e = writeAll(fd, content.data(), content.size());
        ::close(fd);
        if (e != 0) {
            ::unlink(absolutePath(path).c_str());
            return FsResult::fail(codeFromErrno(e), "write failed (errno " + std::to_string(e) + ")");
        }
        return FsResult::success();
    }
    FsResult moveNoReplace(const std::string& from, const std::string& to) override {
        // link() fails with EEXIST when the target exists, so the move never replaces anything; then drop the old name.
        const std::string src = absolutePath(from), dst = absolutePath(to);
        if (::link(src.c_str(), dst.c_str()) != 0) return errnoFail("link (no-replace move)", errno);
        if (::unlink(src.c_str()) != 0) {
            const int e = errno;
            ::unlink(dst.c_str());  // do not leave two names behind
            return errnoFail("unlink (after move)", e);
        }
        return FsResult::success();
    }
    FsResult removeFile(const std::string& path) override {
        if (::unlink(absolutePath(path).c_str()) != 0) return errnoFail("unlink", errno);
        return FsResult::success();
    }
    FsResult removeDirectory(const std::string& path) override {
        if (::rmdir(absolutePath(path).c_str()) != 0) return errnoFail("rmdir", errno);
        return FsResult::success();
    }
    FsResult stat(const std::string& path, FileStat* out) override {
        struct ::stat st {};
        if (::stat(absolutePath(path).c_str(), &st) != 0) return errnoFail("stat", errno);
        out->size = static_cast<std::uint64_t>(st.st_size);
        out->mtime100ns = filetimeFromUnix(st.st_mtim);
        out->volumeSerial = static_cast<std::uint64_t>(st.st_dev);
        out->fileIndex = static_cast<std::uint64_t>(st.st_ino);
        out->isDirectory = S_ISDIR(st.st_mode);
        return FsResult::success();
    }
    FsResult listDirectory(const std::string& path, std::vector<std::string>* names) override {
        names->clear();
        DIR* d = ::opendir(absolutePath(path).c_str());
        if (!d) return errnoFail("opendir", errno);
        while (struct dirent* ent = ::readdir(d)) {
            const std::string n = ent->d_name;
            if (n != "." && n != "..") names->push_back(n);
        }
        ::closedir(d);
        std::sort(names->begin(), names->end());
        return FsResult::success();
    }
    FsResult readSmallFile(const std::string& path, std::string* content) override {
        const int fd = ::open(absolutePath(path).c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return errnoFail("open", errno);
        char buf[65536];
        std::size_t total = 0;
        for (;;) {
            const ssize_t n = ::read(fd, buf + total, sizeof(buf) - total);
            if (n < 0) {
                if (errno == EINTR) continue;
                const int e = errno;
                ::close(fd);
                return errnoFail("read", e);
            }
            if (n == 0) break;
            total += static_cast<std::size_t>(n);
            if (total == sizeof(buf)) break;
        }
        ::close(fd);
        content->assign(buf, total);
        return FsResult::success();
    }
    FsResult freeSpace(const std::string& folder, std::uint64_t* bytes) override {
        struct statvfs v {};
        if (::statvfs(absolutePath(folder).c_str(), &v) != 0) return errnoFail("statvfs", errno);
        *bytes = static_cast<std::uint64_t>(v.f_bavail) * static_cast<std::uint64_t>(v.f_frsize);
        return FsResult::success();
    }
    FsResult copyNewFileHashed(const std::string& src, const std::string& dst, const CancellationToken& token, CopyResult* out) override {
        const int in = ::open(absolutePath(src).c_str(), O_RDONLY | O_CLOEXEC);
        if (in < 0) return errnoFail("open source", errno);
        const int o = ::open(absolutePath(dst).c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (o < 0) {
            const int e = errno;
            ::close(in);
            return errnoFail("create snapshot", e);
        }
        Sha256 h;
        std::vector<char> buf(1 << 20);
        std::uint64_t total = 0;
        FsResult res = FsResult::success();
        for (;;) {
            if (token.isCancellationRequested()) { res = FsResult::fail(kErrCancelled, "cancelled"); break; }
            const ssize_t n = ::read(in, buf.data(), buf.size());
            if (n < 0) {
                if (errno == EINTR) continue;
                res = errnoFail("read", errno);
                break;
            }
            if (n == 0) break;
            const int e = writeAll(o, buf.data(), static_cast<std::size_t>(n));
            if (e != 0) { res = FsResult::fail(codeFromErrno(e), "write failed (errno " + std::to_string(e) + ")"); break; }
            h.update(buf.data(), static_cast<std::size_t>(n));
            total += static_cast<std::uint64_t>(n);
        }
        ::close(in);
        ::close(o);
        if (!res.ok) { ::unlink(absolutePath(dst).c_str()); return res; }
        out->bytes = total;
        out->sha256 = h.hexDigest();
        return res;
    }
    FsResult hashFile(const std::string& path, const CancellationToken& token, std::string* sha, std::uint64_t* bytes) override {
        const int in = ::open(absolutePath(path).c_str(), O_RDONLY | O_CLOEXEC);
        if (in < 0) return errnoFail("open", errno);
        Sha256 h;
        std::vector<char> buf(1 << 20);
        std::uint64_t total = 0;
        FsResult res = FsResult::success();
        for (;;) {
            if (token.isCancellationRequested()) { res = FsResult::fail(kErrCancelled, "cancelled"); break; }
            const ssize_t n = ::read(in, buf.data(), buf.size());
            if (n < 0) {
                if (errno == EINTR) continue;
                res = errnoFail("read", errno);
                break;
            }
            if (n == 0) break;
            h.update(buf.data(), static_cast<std::size_t>(n));
            total += static_cast<std::uint64_t>(n);
        }
        ::close(in);
        if (!res.ok) return res;
        *sha = h.hexDigest();
        *bytes = total;
        return res;
    }
};

// Process state from /proc/<pid>/stat: the state letter and the start time in clock ticks since boot (0 if unknown).
struct ProcStat {
    bool readable = false;
    char state = '?';
    std::uint64_t startTicks = 0;
};

ProcStat readProcStat(unsigned long pid) {
    ProcStat out;
    std::ifstream f("/proc/" + std::to_string(pid) + "/stat");
    if (!f) return out;
    std::string line((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    // Fields after the parenthesised command name: state is field 3, starttime is field 22.
    const std::size_t close = line.rfind(')');
    if (close == std::string::npos || close + 2 >= line.size()) return out;
    std::istringstream rest(line.substr(close + 2));
    std::string tok;
    std::vector<std::string> fields;
    while (rest >> tok) fields.push_back(tok);
    if (fields.size() < 20) return out;
    out.readable = true;
    out.state = fields[0][0];
    out.startTicks = std::strtoull(fields[19].c_str(), nullptr, 10);
    return out;
}

}  // namespace

std::shared_ptr<IFileOps> makeWinFileOps() { return std::make_shared<PosixFileOps>(); }

std::wstring winLongPath(const std::string& utf8) { return decodeUtf8(absolutePath(utf8)); }
std::wstring utf8ToWide(const std::string& utf8) { return decodeUtf8(utf8); }
std::string wideToUtf8(const std::wstring& wide) { return encodeUtf8(wide); }

unsigned long currentProcessId() { return static_cast<unsigned long>(::getpid()); }

std::uint64_t processStartTime100ns(unsigned long pid) {
    const ProcStat ps = readProcStat(pid);
    if (!ps.readable || ps.startTicks == 0) return 0;
    const long hz = ::sysconf(_SC_CLK_TCK);
    if (hz <= 0) return 0;
    // Same unit as the Win32 path (100 ns); only equality matters for pid-reuse detection.
    return ps.startTicks * (10000000ULL / static_cast<std::uint64_t>(hz));
}

bool pathExists(const std::string& p) {
    struct ::stat st {};
    return ::stat(absolutePath(p).c_str(), &st) == 0;
}

bool deleteFileBestEffort(const std::string& p) {
    const std::string a = absolutePath(p);
    if (::unlink(a.c_str()) == 0) return true;
    if (errno == ENOENT) return true;  // missing counts as gone
    struct ::stat st {};
    return ::stat(a.c_str(), &st) != 0;
}

bool processIsAlive(unsigned long pid, std::uint64_t startTime) {
    if (pid == 0) return false;
    if (::kill(static_cast<pid_t>(pid), 0) != 0) {
        // EPERM: the process exists but belongs to someone else. Treat it as alive so it is never swept.
        return errno == EPERM;
    }
    const ProcStat ps = readProcStat(pid);
    if (ps.readable && (ps.state == 'Z' || ps.state == 'X')) return false;  // exited, not yet reaped
    if (startTime != 0 && ps.readable && ps.startTicks != 0) {
        const long hz = ::sysconf(_SC_CLK_TCK);
        if (hz > 0 && ps.startTicks * (10000000ULL / static_cast<std::uint64_t>(hz)) != startTime) return false;  // pid reused
    }
    return true;
}

std::string joinPath(const std::string& folder, const std::string& name) {
    if (folder.empty()) return name;
    const char last = folder.back();
    return last == '/' ? folder + name : folder + "/" + name;
}

bool samePathCaseInsensitive(const std::string& a, const std::string& b) {
    auto norm = [](std::string s) {
        for (auto& c : s) if (c == '\\') c = '/';
        return foldCaseKey(s);
    };
    return norm(a) == norm(b);
}

}  // namespace pdffix::pexport

#endif  // !_WIN32
