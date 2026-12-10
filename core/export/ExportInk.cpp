#include "export/ExportInk.h"

#include <algorithm>
#include <cstdint>
#include <set>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace pdffix::pexport {

const char* toString(InkPresence p) {
    switch (p) {
        case InkPresence::Present: return "Present";
        case InkPresence::PresentZeroCoverage: return "PresentZeroCoverage";
        case InkPresence::Absent: return "Absent";
        case InkPresence::Unavailable: return "Unavailable";
    }
    return "?";
}

bool InkInventoryEntry::presentOnAnyPage() const {
    for (auto p : presence)
        if (p == InkPresence::Present || p == InkPresence::PresentZeroCoverage) return true;
    return false;
}
bool InkInventoryEntry::absentOnAllPages() const {
    if (presence.empty()) return false;
    for (auto p : presence)
        if (p != InkPresence::Absent) return false;
    return true;
}

namespace {
std::string asciiLower(const std::string& s) {
    std::string o = s;
    for (auto& c : o)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return o;
}
std::vector<std::string> words(const std::string& lower) {
    std::vector<std::string> w;
    std::string cur;
    for (unsigned char c : lower) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) cur.push_back(static_cast<char>(c));
        else if (!cur.empty()) { w.push_back(cur); cur.clear(); }
    }
    if (!cur.empty()) w.push_back(cur);
    return w;
}
bool has(const std::vector<std::string>& w, const char* x) { return std::find(w.begin(), w.end(), x) != w.end(); }
}  // namespace

InkCategory classifyInk(const std::string& name) {
    const auto w = words(asciiLower(name));
    if (has(w, "diecut") || has(w, "dieline") || has(w, "cutcontour") || has(w, "cutter") || has(w, "cutline") ||
        (has(w, "die") && (has(w, "cut") || has(w, "line"))))
        return InkCategory::DieCut;
    if (has(w, "crease") || has(w, "creasing") || has(w, "perf") || has(w, "perforation") || has(w, "scoring") || has(w, "score"))
        return InkCategory::Crease;
    if (has(w, "foil") || has(w, "foiling")) return InkCategory::Foil;
    if (has(w, "varnish") || has(w, "spotuv") || (has(w, "spot") && has(w, "uv")) || has(w, "uv") || has(w, "gloss") || has(w, "coating"))
        return InkCategory::Varnish;
    if (has(w, "white") || has(w, "opaque")) return InkCategory::White;
    if (has(w, "emboss") || has(w, "embossing") || has(w, "deboss") || has(w, "braille") || has(w, "lamination") || has(w, "technical") ||
        has(w, "keyline") || has(w, "stamp"))
        return InkCategory::OtherTechnical;
    return InkCategory::Spot;
}

InkIdentity makeProcessInk(ProcessChannel c) {
    InkIdentity i;
    i.channel = c;
    i.category = InkCategory::Process;
    switch (c) {
        case ProcessChannel::Cyan: i.name = "Cyan"; break;
        case ProcessChannel::Magenta: i.name = "Magenta"; break;
        case ProcessChannel::Yellow: i.name = "Yellow"; break;
        case ProcessChannel::Black: i.name = "Black"; break;
        case ProcessChannel::None: break;
    }
    return i;
}
InkIdentity makeSpotInk(const std::string& name) {
    InkIdentity i;
    i.name = name;
    i.category = classifyInk(name);
    return i;
}

InkInventory buildInkInventory(const std::vector<int>& pages, const std::vector<PageInkReport>& reports) {
    InkInventory inv;
    auto find = [&](const InkIdentity& k) -> InkInventoryEntry* {
        for (auto& e : inv.inks)
            if (e.ink.sameInk(k)) return &e;
        return nullptr;
    };
    auto reportFor = [&](int page) -> const PageInkReport* {
        for (auto& r : reports)
            if (r.pageIndex == page) return &r;
        return nullptr;
    };
    // pass 1: discover inks DOCUMENT-WIDE (every report, ascending page order, declaration order), not only on the
    // exported pages, so an ink that exists elsewhere in the document can be reported absent on the exported pages.
    std::vector<const PageInkReport*> sorted;
    for (const auto& r : reports) sorted.push_back(&r);
    std::stable_sort(sorted.begin(), sorted.end(), [](const PageInkReport* a, const PageInkReport* b) { return a->pageIndex < b->pageIndex; });
    for (const PageInkReport* r : sorted) {
        if (!r->identityAvailable) continue;
        for (const auto& pi : r->inks)
            if (!find(pi.ink)) {
                InkInventoryEntry e;
                e.ink = pi.ink;
                if (e.ink.isProcess()) e.ink.category = InkCategory::Process;
                inv.inks.push_back(e);
            }
    }
    // order: process C,M,Y,K first (stable), then the rest in first-appearance order
    std::stable_sort(inv.inks.begin(), inv.inks.end(), [](const InkInventoryEntry& a, const InkInventoryEntry& b) {
        auto rank = [](const InkIdentity& i) { return i.isProcess() ? static_cast<int>(i.channel) : 100; };
        return rank(a.ink) < rank(b.ink);
    });
    // pass 2: per page presence
    for (auto& e : inv.inks) {
        for (int page : pages) {
            e.pages.push_back(page);
            const PageInkReport* r = reportFor(page);
            if (!r || !r->identityAvailable) {
                e.presence.push_back(InkPresence::Unavailable);
                continue;
            }
            const PageInk* hit = nullptr;
            for (const auto& pi : r->inks)
                if (pi.ink.sameInk(e.ink)) { hit = &pi; break; }
            if (!hit) e.presence.push_back(InkPresence::Absent);
            else if (hit->maxCoverage == 0.0) e.presence.push_back(InkPresence::PresentZeroCoverage);
            else e.presence.push_back(InkPresence::Present);
        }
    }
    return inv;
}

bool inkSelected(const InkSelection& sel, const InkIdentity& ink) {
    switch (sel.mode) {
        case InkSelectionMode::AllInks: return true;
        case InkSelectionMode::ProcessOnly: return ink.isProcess();
        case InkSelectionMode::SpotsOnly: return !ink.isProcess();
        case InkSelectionMode::Explicit:
            for (const auto& e : sel.explicitInks)
                if (e.sameInk(ink)) return true;
            return false;
    }
    return false;
}

// ---- naming -------------------------------------------------------------------------------------------------------
namespace {
// Returns the length of the valid UTF-8 sequence at s[i], or 0 if invalid.
size_t utf8Len(const std::string& s, size_t i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    size_t n = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3 : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
    if (n == 0 || i + n > s.size()) return 0;
    for (size_t k = 1; k < n; ++k)
        if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return 0;
    if (n == 3) {
        unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
        if (c == 0xE0 && c1 < 0xA0) return 0;   // overlong
        if (c == 0xED && c1 >= 0xA0) return 0;  // surrogates
    }
    if (n == 4) {
        unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
        if (c == 0xF0 && c1 < 0x90) return 0;
        if (c == 0xF4 && c1 >= 0x90) return 0;
    }
    return n;
}
std::uint32_t fnv1a(const std::string& s) {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : s) { h ^= c; h *= 16777619u; }
    return h;
}
std::string hex8(std::uint32_t v) {
    static const char* d = "0123456789abcdef";
    std::string o(8, '0');
    for (int i = 7; i >= 0; --i) { o[i] = d[v & 15]; v >>= 4; }
    return o;
}
bool reservedDeviceStem(const std::string& stemLower) {
    static const char* names[] = {"con", "prn", "aux", "nul", "conin$", "conout$", "clock$"};
    for (auto n : names) if (stemLower == n) return true;
    if (stemLower.size() == 4 && (stemLower.compare(0, 3, "com") == 0 || stemLower.compare(0, 3, "lpt") == 0) &&
        stemLower[3] >= '0' && stemLower[3] <= '9')
        return true;
    return false;
}
}  // namespace

std::string sanitizeFileComponent(const std::string& utf8, size_t maxBytes) {
    std::string out;
    for (size_t i = 0; i < utf8.size();) {
        size_t n = utf8Len(utf8, i);
        if (n == 0) { out.push_back('_'); ++i; continue; }
        if (n == 1) {
            unsigned char c = static_cast<unsigned char>(utf8[i]);
            if (c < 0x20 || c == 0x7F || std::string("<>:\"/\\|?*").find(static_cast<char>(c)) != std::string::npos) out.push_back('_');
            else out.push_back(static_cast<char>(c));
        } else {
            // C1 controls U+0080..U+009F encoded as C2 80..C2 9F are control characters
            if (n == 2 && static_cast<unsigned char>(utf8[i]) == 0xC2 && static_cast<unsigned char>(utf8[i + 1]) < 0xA0) out.push_back('_');
            else out.append(utf8, i, n);
        }
        i += n;
    }
    // truncate on a code point boundary, adding a hash of the ORIGINAL so distinct long names stay distinct
    if (out.size() > maxBytes) {
        size_t keep = maxBytes > 9 ? maxBytes - 9 : 0;
        while (keep > 0 && (static_cast<unsigned char>(out[keep]) & 0xC0) == 0x80) --keep;
        out = out.substr(0, keep) + "-" + hex8(fnv1a(utf8));
    }
    // trailing dots and spaces are not allowed by Windows
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    if (out.empty()) out = "_";
    // reserved device names, with or without an extension ("CON", "con.txt", "NUL.tar.gz")
    std::string stem = out.substr(0, out.find('.'));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    if (reservedDeviceStem(asciiLower(stem))) out = "_" + out;
    return out;
}

std::string foldCaseKey(const std::string& utf8) {
#ifdef _WIN32
    if (utf8.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return asciiLower(utf8);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), w.data(), n);
    // The NTFS comparison folds with its $UpCase table; uppercase mapping via LCMapStringEx is the closest public API.
    int m = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, w.c_str(), n, nullptr, 0, nullptr, nullptr, 0);
    if (m <= 0) return asciiLower(utf8);
    std::wstring u(static_cast<size_t>(m), L'\0');
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, w.c_str(), n, u.data(), m, nullptr, nullptr, 0);
    int b = WideCharToMultiByte(CP_UTF8, 0, u.c_str(), m, nullptr, 0, nullptr, nullptr);
    std::string o(static_cast<size_t>(b), '\0');
    WideCharToMultiByte(CP_UTF8, 0, u.c_str(), m, o.data(), b, nullptr, nullptr);
    return o;
#else
    return asciiLower(utf8);
#endif
}

void makeUniqueCaseInsensitive(std::vector<std::string>* names) {
    std::set<std::string> used;
    for (auto& n : *names) {
        std::string cand = n;
        int k = 1;
        while (used.count(foldCaseKey(cand))) cand = n + "-" + std::to_string(++k);
        used.insert(foldCaseKey(cand));
        n = cand;
    }
}

}  // namespace pdffix::pexport
