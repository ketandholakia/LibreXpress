// Phase 8.0 Stage E spike: new-file-only publishing, collisions between processes, rollback, stale temp-dir ownership and
// I/O failure injection (disk-full style) with libtiff. Standalone development spike; not a CTest target, never packaged.
//   phase8_publish_spike selftest <workdir>      runs all single-process checks
//   phase8_publish_spike race <path> <ms>        child: tries to reserve <path> with CREATE_NEW at an agreed instant; prints WIN/LOSE
//   phase8_publish_spike hold <tempdir>          child: creates an owned temp dir with owner marker, then sleeps (to be killed)
#include <tiffio.h>
#include <windows.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static std::wstring W(const std::string& u) {
    int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, nullptr, 0);
    std::wstring w(n ? n - 1 : 0, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, w.data(), n);
    return w;
}
static bool exists(const std::string& p) { return GetFileAttributesW(W(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
static int failures = 0;
static void check(bool ok, const char* what) { std::printf("%-4s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) ++failures; }

// reservation = create the destination name atomically; fails if anything (file, dir) already has the name
static bool reserve(const std::string& p) {
    HANDLE h = CreateFileW(W(p).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}
// publish = rename temp over the reserved placeholder is NOT allowed without REPLACE_EXISTING, so the scheme is:
// the placeholder is deleted by us immediately before MoveFileExW(no replace); a racing creator in that window makes the
// move fail (never overwrites). Alternative tested: hard-link publish with CreateHardLinkW (fails if exists) then delete temp.
static bool publishMove(const std::string& tmp, const std::string& dst) {
    return MoveFileExW(W(tmp).c_str(), W(dst).c_str(), 0) != 0;  // flags 0: no MOVEFILE_REPLACE_EXISTING
}
static bool publishLink(const std::string& tmp, const std::string& dst) {
    if (!CreateHardLinkW(W(dst).c_str(), W(tmp).c_str(), nullptr)) return false;
    DeleteFileW(W(tmp).c_str());
    return true;
}
static void write(const std::string& p, const char* s) {
    HANDLE h = CreateFileW(W(p).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD n; WriteFile(h, s, (DWORD)strlen(s), &n, nullptr); CloseHandle(h);
}
static std::string read(const std::string& p) {
    HANDLE h = CreateFileW(W(p).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "<missing>";
    char b[256]; DWORD n = 0; ReadFile(h, b, 255, &n, nullptr); CloseHandle(h); b[n] = 0; return b;
}

// libtiff write failure injection: fail after `limit` bytes with ENOSPC
struct Mem { std::vector<char> d; size_t pos = 0; size_t limit = 0; };
static tmsize_t rd(thandle_t, void*, tmsize_t) { return -1; }
static tmsize_t wr(thandle_t h, void* b, tmsize_t n) {
    Mem* m = (Mem*)h;
    if (m->pos + n > m->limit) { errno = ENOSPC; return -1; }
    if (m->d.size() < m->pos + n) m->d.resize(m->pos + n);
    memcpy(&m->d[m->pos], b, n); m->pos += n; return n;
}
static toff_t sk(thandle_t h, toff_t o, int w) { Mem* m = (Mem*)h; if (w == SEEK_SET) m->pos = (size_t)o; else if (w == SEEK_CUR) m->pos += (size_t)o; else m->pos = m->d.size() + (size_t)o; return m->pos; }
static int cl(thandle_t) { return 0; }
static toff_t sz(thandle_t h) { return ((Mem*)h)->d.size(); }
static int dummy_map(thandle_t, void**, toff_t*) { return 0; }
static void dummy_unmap(thandle_t, void*, toff_t) {}

static void tiffFail(size_t limit, bool* stripFailed, bool* closeFailed, int* errnoSeen) {
    Mem m; m.limit = limit;
    TIFF* t = TIFFClientOpen("mem", "w", &m, rd, wr, sk, cl, sz, dummy_map, dummy_unmap);
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 1000u); TIFFSetField(t, TIFFTAG_IMAGELENGTH, 1000u); TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1); TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_NONE); TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 10u);
    std::vector<unsigned char> row(10000, 7);
    *stripFailed = false;
    for (int s = 0; s < 100; ++s) if (TIFFWriteEncodedStrip(t, s, row.data(), (tmsize_t)row.size()) < 0) { *stripFailed = true; break; }
    *errnoSeen = errno;
    int ok = *stripFailed ? 0 : TIFFWriteDirectory(t);
    *closeFailed = !ok;
    TIFFClose(t);
}

int main(int argc, char** argv) {
    std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "race") {  // spin until the agreed wall-clock time, then try to reserve
        std::string p = argv[2]; long long when = _atoi64(argv[3]);
        FILETIME ft; ULARGE_INTEGER u;
        do { GetSystemTimeAsFileTime(&ft); u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime; } while ((long long)(u.QuadPart / 10000) < when);
        std::printf("%s\n", reserve(p) ? "WIN" : "LOSE");
        return 0;
    }
    if (cmd == "hold") {  // simulate an export process that owns a temp dir and then dies (killed by the parent)
        std::string d = argv[2];
        CreateDirectoryW(W(d).c_str(), nullptr);
        char b[64]; sprintf(b, "pid=%lu", GetCurrentProcessId());
        write(d + "/owner.txt", b);
        write(d + "/partial.tif", "partial");
        std::printf("held\n"); std::fflush(stdout);
        Sleep(60000);
        return 0;
    }
    if (cmd != "selftest") return 2;
    std::string w = argv[2];
    CreateDirectoryW(W(w).c_str(), nullptr);

    // 1. reservation collisions
    std::string a = w + "/a.tif";
    DeleteFileW(W(a).c_str());
    check(reserve(a), "first CREATE_NEW reservation succeeds");
    check(!reserve(a), "second reservation of same name fails (file exists)");
    DeleteFileW(W(a).c_str());
    CreateDirectoryW(W(a).c_str(), nullptr);
    check(!reserve(a), "reservation fails when a DIRECTORY has the name");
    RemoveDirectoryW(W(a).c_str());

    // 2. move without replace never overwrites
    write(w + "/tmp1.bin", "NEW");
    write(w + "/exist.tif", "OLD");
    check(!publishMove(w + "/tmp1.bin", w + "/exist.tif"), "MoveFileEx(no REPLACE_EXISTING) refuses existing destination");
    check(read(w + "/exist.tif") == "OLD", "existing destination content untouched");
    check(!publishLink(w + "/tmp1.bin", w + "/exist.tif"), "CreateHardLink publish refuses existing destination");
    check(exists(w + "/tmp1.bin"), "temp file still present after refused publish (nothing lost)");
    DeleteFileW(W(w + "/tmp1.bin").c_str()); DeleteFileW(W(w + "/exist.tif").c_str());

    // 3. multi-file publish with rollback when the 3rd destination collides (existing file belongs to someone else)
    {
        std::string names[4] = {"j_C.tif", "j_M.tif", "j_Y.tif", "j_K.tif"};
        std::string td = w + "/.librexpress-export-test";
        CreateDirectoryW(W(td).c_str(), nullptr);
        for (auto& n : names) write(td + "/" + n, ("data " + n).c_str());
        write(w + "/j_Y.tif", "SOMEONE ELSE");  // collision appears after planning
        std::vector<std::string> done; bool failed = false;
        for (auto& n : names) {
            if (!publishMove(td + "/" + n, w + "/" + n)) { failed = true; break; }
            done.push_back(n);
        }
        check(failed && done.size() == 2, "publish stops at colliding 3rd file");
        for (auto& n : done) MoveFileExW(W(w + "/" + n).c_str(), W(td + "/" + n).c_str(), 0);  // roll back: move back into temp dir
        bool clean = !exists(w + "/j_C.tif") && !exists(w + "/j_M.tif") && read(w + "/j_Y.tif") == "SOMEONE ELSE";
        check(clean, "rollback leaves destination folder exactly as before (foreign file untouched, no partial set)");
        for (auto& n : names) DeleteFileW(W(td + "/" + n).c_str());
        RemoveDirectoryW(W(td).c_str()); DeleteFileW(W(w + "/j_Y.tif").c_str());
        check(!exists(td), "temp dir removed after rollback");
    }

    // 4. cancellation between published files == same rollback path (flag after file 2)
    {
        std::string td = w + "/.librexpress-export-cancel";
        CreateDirectoryW(W(td).c_str(), nullptr);
        for (int i = 0; i < 4; ++i) write(td + "/c" + std::to_string(i) + ".tif", "x");
        int published = 0; bool cancelled = false;
        for (int i = 0; i < 4; ++i) {
            if (i == 2) { cancelled = true; break; }
            publishMove(td + "/c" + std::to_string(i) + ".tif", w + "/c" + std::to_string(i) + ".tif"); ++published;
        }
        for (int i = 0; i < published; ++i) MoveFileExW(W(w + "/c" + std::to_string(i) + ".tif").c_str(), W(td + "/c" + std::to_string(i) + ".tif").c_str(), 0);
        bool clean = !exists(w + "/c0.tif") && !exists(w + "/c1.tif");
        for (int i = 0; i < 4; ++i) DeleteFileW(W(td + "/c" + std::to_string(i) + ".tif").c_str());
        RemoveDirectoryW(W(td).c_str());
        check(cancelled && clean && !exists(td), "cancel during publication rolls back and removes temp dir");
    }

    // 5. rename atomicity on same volume: reader never sees a half file (size check of destination right after move)
    {
        write(w + "/big.tmp", "0123456789");
        publishMove(w + "/big.tmp", w + "/big.tif");
        check(read(w + "/big.tif") == "0123456789", "published file complete immediately after move");
        DeleteFileW(W(w + "/big.tif").c_str());
    }

    // 6. cross-volume move is NOT atomic: temp dir must be on the destination volume
    {
        char tmpPath[MAX_PATH]; GetTempPathA(MAX_PATH, tmpPath);
        std::printf("INFO %%TEMP%%=%s destination=%s -> temp dir for exports must be created INSIDE the destination folder (same volume)\n", tmpPath, w.c_str());
    }

    // 7. libtiff I/O failure injection (stands in for disk full)
    {
        bool sf, cf; int en;
        tiffFail(300000, &sf, &cf, &en);
        check(sf, "libtiff reports failure from TIFFWriteEncodedStrip when the underlying write fails (ENOSPC injected at 300000 B)");
        check(en == ENOSPC || en == 0, "errno available to caller after failure (ENOSPC or cleared)");
        tiffFail(100000000, &sf, &cf, &en);
        check(!sf && !cf, "no failure when there is room (control)");
        tiffFail(1000000 - 5, &sf, &cf, &en);   // fails during directory write after all strips fit? (strips total 1,000,000 bytes)
        check(sf || cf, "failure while writing the final strip/directory is detected, not silent");
    }

    // 8. long path + unicode destination via \\?\ prefix
    {
        char full[MAX_PATH]; GetFullPathNameA(w.c_str(), MAX_PATH, full, nullptr);
        std::string p = std::string("\\\\?\\") + full;
        for (int i = 0; i < 6; ++i) { p += "\\directory_with_a_long_name_number_" + std::to_string(i) + "_padding_padding_padding"; CreateDirectoryW(W(p).c_str(), nullptr); }
        std::string uni = p + u8"\\\u00fcber_\u65e5\u672c\u8a9e.tif";
        check(reserve(uni) && !reserve(uni), "reservation works on a >260 char Unicode path (\\\\?\\ prefix) and detects collision");
        DeleteFileW(W(uni).c_str());
    }
    std::printf("failures=%d\n", failures);
    return failures ? 1 : 0;
}
