#include "export/ExportFileOps.h"

#include <algorithm>

#include "export/ExportInk.h"  // foldCaseKey
#include "export/Sha256.h"

// The Win32 implementation. The POSIX implementation lives in ExportFileOps_posix.cpp; exactly one of the two is compiled.
#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace pdffix::pexport {
namespace {

std::wstring widen(const std::string& u) {
    if (u.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), static_cast<int>(u.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u.c_str(), static_cast<int>(u.size()), w.data(), n);
    return w;
}
std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

// Absolute, normalised, \\?\-prefixed wide path (long-path safe).
std::wstring winPath(const std::string& utf8) {
    std::wstring w = widen(utf8);
    if (w.rfind(L"\\\\?\\", 0) == 0) return w;
    DWORD n = GetFullPathNameW(w.c_str(), 0, nullptr, nullptr);
    if (n == 0) return w;
    std::wstring full(n, L'\0');
    DWORD m = GetFullPathNameW(w.c_str(), n, full.data(), nullptr);
    full.resize(m);
    if (full.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + full.substr(2);
    return L"\\\\?\\" + full;
}

FsResult lastError(const char* what) {
    DWORD e = GetLastError();
    return FsResult::fail(e, std::string(what) + " failed (Win32 error " + std::to_string(e) + ")");
}

std::uint64_t ft64(const FILETIME& f) { return (static_cast<std::uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; }

class WinFileOps final : public IFileOps {
public:
    FsResult createDirectoryExclusive(const std::string& path) override {
        if (!CreateDirectoryW(winPath(path).c_str(), nullptr)) return lastError("CreateDirectory");
        return FsResult::success();
    }
    FsResult createFileExclusive(const std::string& path, const std::string& content) override {
        HANDLE h = CreateFileW(winPath(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return lastError("CreateFile(CREATE_NEW)");
        DWORD written = 0;
        BOOL ok = content.empty() ? TRUE : WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
        DWORD e = GetLastError();
        CloseHandle(h);
        if (!ok || written != content.size()) {
            DeleteFileW(winPath(path).c_str());
            return FsResult::fail(e ? e : kErrDiskFull, "WriteFile failed");
        }
        return FsResult::success();
    }
    FsResult moveNoReplace(const std::string& from, const std::string& to) override {
        // flags = 0: no MOVEFILE_REPLACE_EXISTING, so the OS refuses to overwrite an existing target.
        if (!MoveFileExW(winPath(from).c_str(), winPath(to).c_str(), 0)) return lastError("MoveFileEx");
        return FsResult::success();
    }
    FsResult removeFile(const std::string& path) override {
        if (!DeleteFileW(winPath(path).c_str())) return lastError("DeleteFile");
        return FsResult::success();
    }
    FsResult removeDirectory(const std::string& path) override {
        if (!RemoveDirectoryW(winPath(path).c_str())) return lastError("RemoveDirectory");
        return FsResult::success();
    }
    FsResult stat(const std::string& path, FileStat* out) override {
        HANDLE h = CreateFileW(winPath(path).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h == INVALID_HANDLE_VALUE) return lastError("open for stat");
        BY_HANDLE_FILE_INFORMATION i{};
        BOOL ok = GetFileInformationByHandle(h, &i);
        DWORD e = GetLastError();
        CloseHandle(h);
        if (!ok) return FsResult::fail(e, "GetFileInformationByHandle failed");
        out->size = (static_cast<std::uint64_t>(i.nFileSizeHigh) << 32) | i.nFileSizeLow;
        out->mtime100ns = ft64(i.ftLastWriteTime);
        out->volumeSerial = i.dwVolumeSerialNumber;
        out->fileIndex = (static_cast<std::uint64_t>(i.nFileIndexHigh) << 32) | i.nFileIndexLow;
        out->isDirectory = (i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        return FsResult::success();
    }
    FsResult listDirectory(const std::string& path, std::vector<std::string>* names) override {
        names->clear();
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((winPath(path) + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return lastError("FindFirstFile");
        do {
            std::wstring n = fd.cFileName;
            if (n != L"." && n != L"..") names->push_back(narrow(n));
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        std::sort(names->begin(), names->end());
        return FsResult::success();
    }
    FsResult readSmallFile(const std::string& path, std::string* content) override {
        HANDLE h = CreateFileW(winPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return lastError("open");
        char buf[65536];
        DWORD n = 0;
        BOOL ok = ReadFile(h, buf, sizeof(buf), &n, nullptr);
        DWORD e = GetLastError();
        CloseHandle(h);
        if (!ok) return FsResult::fail(e, "ReadFile failed");
        content->assign(buf, n);
        return FsResult::success();
    }
    FsResult freeSpace(const std::string& folder, std::uint64_t* bytes) override {
        ULARGE_INTEGER avail{}, total{}, freeb{};
        if (!GetDiskFreeSpaceExW(winPath(folder).c_str(), &avail, &total, &freeb)) return lastError("GetDiskFreeSpaceEx");
        *bytes = avail.QuadPart;
        return FsResult::success();
    }
    FsResult copyNewFileHashed(const std::string& src, const std::string& dst, const CancellationToken& token, CopyResult* out) override {
        HANDLE in = CreateFileW(winPath(src).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (in == INVALID_HANDLE_VALUE) return lastError("open source");
        HANDLE o = CreateFileW(winPath(dst).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (o == INVALID_HANDLE_VALUE) { FsResult r = lastError("create snapshot"); CloseHandle(in); return r; }
        Sha256 h;
        std::vector<char> buf(1 << 20);
        std::uint64_t total = 0;
        FsResult res = FsResult::success();
        for (;;) {
            if (token.isCancellationRequested()) { res = FsResult::fail(kErrCancelled, "cancelled"); break; }
            DWORD n = 0;
            if (!ReadFile(in, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr)) { res = lastError("ReadFile"); break; }
            if (n == 0) break;
            DWORD w = 0;
            if (!WriteFile(o, buf.data(), n, &w, nullptr) || w != n) { res = FsResult::fail(GetLastError() ? GetLastError() : kErrDiskFull, "WriteFile failed"); break; }
            h.update(buf.data(), n);
            total += n;
        }
        CloseHandle(in);
        CloseHandle(o);
        if (!res.ok) { DeleteFileW(winPath(dst).c_str()); return res; }
        out->bytes = total;
        out->sha256 = h.hexDigest();
        return res;
    }
    FsResult hashFile(const std::string& path, const CancellationToken& token, std::string* sha, std::uint64_t* bytes) override {
        HANDLE in = CreateFileW(winPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (in == INVALID_HANDLE_VALUE) return lastError("open");
        Sha256 h;
        std::vector<char> buf(1 << 20);
        std::uint64_t total = 0;
        FsResult res = FsResult::success();
        for (;;) {
            if (token.isCancellationRequested()) { res = FsResult::fail(kErrCancelled, "cancelled"); break; }
            DWORD n = 0;
            if (!ReadFile(in, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr)) { res = lastError("ReadFile"); break; }
            if (n == 0) break;
            h.update(buf.data(), n);
            total += n;
        }
        CloseHandle(in);
        if (!res.ok) return res;
        *sha = h.hexDigest();
        *bytes = total;
        return res;
    }
};

}  // namespace

std::shared_ptr<IFileOps> makeWinFileOps() { return std::make_shared<WinFileOps>(); }

std::wstring winLongPath(const std::string& utf8) { return winPath(utf8); }
std::wstring utf8ToWide(const std::string& utf8) { return widen(utf8); }
std::string wideToUtf8(const std::wstring& wide) { return narrow(wide); }

unsigned long currentProcessId() { return GetCurrentProcessId(); }

std::uint64_t processStartTime100ns(unsigned long pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    FILETIME c, e, k, u;
    std::uint64_t t = GetProcessTimes(h, &c, &e, &k, &u) ? ft64(c) : 0;
    CloseHandle(h);
    return t;
}

bool pathExists(const std::string& p) { return GetFileAttributesW(winLongPath(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
bool deleteFileBestEffort(const std::string& p) {
    const std::wstring w = winLongPath(p);
    if (GetFileAttributesW(w.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    if (DeleteFileW(w.c_str())) return true;
    return GetFileAttributesW(w.c_str()) == INVALID_FILE_ATTRIBUTES;
}

bool processIsAlive(unsigned long pid, std::uint64_t startTime) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED;  // exists but not ours: treat as alive (never sweep it)
    DWORD code = 0;
    bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    if (alive && startTime != 0) {
        FILETIME c, e, k, u;
        if (GetProcessTimes(h, &c, &e, &k, &u) && ft64(c) != startTime) alive = false;  // pid was reused by another process
    }
    CloseHandle(h);
    return alive;
}

std::string joinPath(const std::string& folder, const std::string& name) {
    if (folder.empty()) return name;
    char last = folder.back();
    return (last == '\\' || last == '/') ? folder + name : folder + "\\" + name;
}

bool samePathCaseInsensitive(const std::string& a, const std::string& b) {
    auto norm = [](std::string s) {
        for (auto& c : s) if (c == '/') c = '\\';
        return foldCaseKey(s);
    };
    return norm(a) == norm(b);
}

}  // namespace pdffix::pexport

#endif  // _WIN32
