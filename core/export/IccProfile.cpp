#include "export/IccProfile.h"

#include <cmath>
#include <cstring>

#include "export/ExportFileOps.h"
#include "export/Sha256.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fstream>
#endif

namespace pdffix::pexport {
namespace {

std::uint32_t be32(const std::uint8_t* p) { return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3]; }
std::int32_t s15f16(const std::uint8_t* p) { return static_cast<std::int32_t>(be32(p)); }
constexpr std::uint32_t sig(const char (&s)[5]) { return (std::uint32_t(std::uint8_t(s[0])) << 24) | (std::uint32_t(std::uint8_t(s[1])) << 16) | (std::uint32_t(std::uint8_t(s[2])) << 8) | std::uint8_t(s[3]); }

void err(IccValidation* v, const char* code, const std::string& m) { v->issues.push_back({IssueSeverity::Error, code, m}); }
void warn(IccValidation* v, const char* code, const std::string& m) { v->issues.push_back({IssueSeverity::Warning, code, m}); }

IccSpace spaceFromSig(std::uint32_t s) {
    if (s == sig("GRAY")) return IccSpace::Gray;
    if (s == sig("RGB ")) return IccSpace::Rgb;
    if (s == sig("CMYK")) return IccSpace::Cmyk;
    if (s == sig("Lab ")) return IccSpace::Lab;
    if (s == sig("XYZ ")) return IccSpace::Xyz;
    return IccSpace::Other;
}
IccClass classFromSig(std::uint32_t s) {
    if (s == sig("scnr")) return IccClass::Input;
    if (s == sig("mntr")) return IccClass::Display;
    if (s == sig("prtr")) return IccClass::Output;
    if (s == sig("link")) return IccClass::DeviceLink;
    if (s == sig("spac")) return IccClass::ColorSpace;
    if (s == sig("abst")) return IccClass::Abstract;
    if (s == sig("nmcl")) return IccClass::NamedColor;
    return IccClass::Unknown;
}

struct Tag { std::uint32_t sig, off, size; };

std::string describe(const std::uint8_t* d, std::size_t n, const Tag& t) {
    if (t.size < 12 || std::size_t(t.off) + t.size > n) return {};
    const std::uint8_t* p = d + t.off;
    const std::uint32_t type = be32(p);
    std::string out;
    if (type == sig("desc")) {  // v2: type, reserved, ascii count, ascii (nul terminated)
        std::uint32_t cnt = be32(p + 8);
        if (cnt > 0 && 12 + std::size_t(cnt) <= t.size) {
            out.assign(reinterpret_cast<const char*>(p + 12), cnt);
            while (!out.empty() && out.back() == '\0') out.pop_back();
        }
    } else if (type == sig("mluc") && t.size >= 28) {  // v4: first record, UTF-16BE
        std::uint32_t recs = be32(p + 8), recSize = be32(p + 12);
        if (recs >= 1 && recSize >= 12) {
            std::uint32_t len = be32(p + 20), off = be32(p + 24);
            if (std::size_t(off) + len <= t.size) {
                for (std::uint32_t i = 0; i + 1 < len; i += 2) {
                    std::uint32_t ch = (p[off + i] << 8) | p[off + i + 1];
                    out.push_back(ch >= 32 && ch < 127 ? char(ch) : '?');  // description is for display only
                }
            }
        }
    }
    if (out.size() > 200) out.resize(200);
    return out;
}

}  // namespace

const char* toString(IccSpace s) {
    switch (s) {
        case IccSpace::Gray: return "Gray";
        case IccSpace::Rgb: return "RGB";
        case IccSpace::Cmyk: return "CMYK";
        case IccSpace::Lab: return "Lab";
        case IccSpace::Xyz: return "XYZ";
        default: return "Other";
    }
}
const char* toString(IccClass c) {
    switch (c) {
        case IccClass::Input: return "Input";
        case IccClass::Display: return "Display";
        case IccClass::Output: return "Output";
        case IccClass::DeviceLink: return "DeviceLink";
        case IccClass::ColorSpace: return "ColorSpace";
        case IccClass::Abstract: return "Abstract";
        case IccClass::NamedColor: return "NamedColor";
        default: return "Unknown";
    }
}

IccSpace iccSpaceForColorMode(TiffColorMode m) {
    switch (m) {
        case TiffColorMode::CompositeCmyk: return IccSpace::Cmyk;
        case TiffColorMode::CompositeRgb: return IccSpace::Rgb;
        case TiffColorMode::Gray: return IccSpace::Gray;
        default: return IccSpace::Other;
    }
}

IccValidation validateIccProfile(const std::uint8_t* d, std::size_t n, IccSpace required, bool asDestination) {
    IccValidation v;
    v.info.sizeBytes = n;
    if (!d || n < kMinIccProfileBytes) { err(&v, "icc.too_small", "The profile is smaller than an ICC header plus tag table."); return v; }
    if (n > kMaxIccProfileBytes) { err(&v, "icc.too_large", "The profile exceeds the " + std::to_string(kMaxIccProfileBytes) + " byte limit."); return v; }
    v.info.sha256 = Sha256::hashHex(d, n);

    v.info.declaredSize = be32(d);
    if (v.info.declaredSize > n) err(&v, "icc.truncated", "The header declares " + std::to_string(v.info.declaredSize) + " bytes but only " + std::to_string(n) + " are present.");
    else if (v.info.declaredSize < n) warn(&v, "icc.trailing_bytes", "The profile has " + std::to_string(n - v.info.declaredSize) + " bytes beyond its declared size.");
    if (v.info.declaredSize < 132) err(&v, "icc.size_field", "The declared profile size is implausible.");
    if (be32(d + 36) != sig("acsp")) { err(&v, "icc.signature", "Missing 'acsp' file signature."); return v; }

    v.info.versionMajor = d[8];
    v.info.versionMinor = d[9] >> 4;
    if (v.info.versionMajor < 2 || v.info.versionMajor > 4) err(&v, "icc.version", "Unsupported ICC version " + std::to_string(v.info.versionMajor) + ".");
    v.info.profileClass = classFromSig(be32(d + 12));
    v.info.dataSpace = spaceFromSig(be32(d + 16));
    v.info.pcs = spaceFromSig(be32(d + 20));
    v.info.headerIntent = be32(d + 64);
    if (v.info.profileClass == IccClass::Unknown) err(&v, "icc.class", "Unknown profile class.");
    if (v.info.profileClass == IccClass::DeviceLink || v.info.profileClass == IccClass::NamedColor || v.info.profileClass == IccClass::Abstract)
        err(&v, "icc.class_unsupported", std::string("Profile class ") + toString(v.info.profileClass) + " cannot describe output pixels.");
    if (v.info.dataSpace != IccSpace::Gray && v.info.dataSpace != IccSpace::Rgb && v.info.dataSpace != IccSpace::Cmyk)
        err(&v, "icc.space_unsupported", std::string("Data colour space ") + toString(v.info.dataSpace) + " is not usable for TIFF output.");
    if (required != IccSpace::Other && v.info.dataSpace != required)
        err(&v, "icc.space_mismatch", std::string("The profile is ") + toString(v.info.dataSpace) + " but the output colour mode needs " + toString(required) + ".");
    if (v.info.pcs != IccSpace::Xyz && v.info.pcs != IccSpace::Lab) err(&v, "icc.pcs", "The profile connection space must be XYZ or Lab.");
    if (v.info.headerIntent > 3) err(&v, "icc.intent_field", "The header rendering-intent field is out of range.");
    {   // D50 illuminant
        const double X = s15f16(d + 68) / 65536.0, Y = s15f16(d + 72) / 65536.0, Z = s15f16(d + 76) / 65536.0;
        if (std::fabs(X - 0.9642) > 0.002 || std::fabs(Y - 1.0) > 0.002 || std::fabs(Z - 0.8249) > 0.002)
            warn(&v, "icc.illuminant", "The header illuminant is not D50.");
    }
    for (int i = 100; i < 128; ++i)
        if (d[i] != 0) { warn(&v, "icc.reserved_bytes", "Reserved header bytes are not zero."); break; }

    // tag table
    const std::size_t limit = std::min<std::size_t>(n, v.info.declaredSize ? v.info.declaredSize : n);
    const std::uint32_t count = be32(d + 128);
    v.info.tagCount = static_cast<int>(std::min<std::uint32_t>(count, 100000));
    if (count == 0 || count > 1000) { err(&v, "icc.tag_count", "Implausible tag count " + std::to_string(count) + "."); return v; }
    if (132 + std::size_t(count) * 12 > limit) { err(&v, "icc.tag_table", "The tag table does not fit in the profile."); return v; }
    std::vector<Tag> tags;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t* e = d + 132 + std::size_t(i) * 12;
        Tag t{be32(e), be32(e + 4), be32(e + 8)};
        if (t.size < 8 || std::uint64_t(t.off) + t.size > limit) {
            err(&v, "icc.tag_bounds", "Tag " + std::string(reinterpret_cast<const char*>(e), 4) + " lies outside the profile.");
            continue;
        }
        if (t.off < 132 + count * 12u) { err(&v, "icc.tag_overlap_table", "A tag overlaps the tag table."); continue; }
        if (t.off % 4 != 0) warn(&v, "icc.tag_alignment", "A tag offset is not 4-byte aligned.");
        for (const Tag& o : tags)
            if (o.sig == t.sig) { warn(&v, "icc.tag_duplicate", "Duplicate tag signature."); break; }
        tags.push_back(t);
    }
    auto find = [&](const char* s) -> const Tag* {
        const std::uint32_t want = (std::uint32_t(std::uint8_t(s[0])) << 24) | (std::uint32_t(std::uint8_t(s[1])) << 16) | (std::uint32_t(std::uint8_t(s[2])) << 8) | std::uint8_t(s[3]);
        for (const Tag& t : tags) if (t.sig == want) return &t;
        return nullptr;
    };
    auto tagType = [&](const Tag* t) { return t ? be32(d + t->off) : 0u; };
    v.info.hasA2B0 = find("A2B0") != nullptr;
    v.info.hasA2B1 = find("A2B1") != nullptr;
    v.info.hasB2A0 = find("B2A0") != nullptr;
    v.info.hasB2A1 = find("B2A1") != nullptr;
    v.info.hasMatrixTrc = find("rXYZ") && find("gXYZ") && find("bXYZ") && find("rTRC") && find("gTRC") && find("bTRC");
    v.info.hasGrayTrc = find("kTRC") != nullptr;
    // LUT tags must have a LUT type
    for (const char* s : {"A2B0", "A2B1", "B2A0", "B2A1"}) {
        const Tag* t = find(s);
        if (!t) continue;
        const std::uint32_t ty = tagType(t);
        if (ty != sig("mft1") && ty != sig("mft2") && ty != sig("mAB ") && ty != sig("mBA "))
            err(&v, "icc.lut_type", std::string("Tag ") + s + " is not a LUT type.");
    }
    if (!find("wtpt") && v.info.profileClass != IccClass::DeviceLink) warn(&v, "icc.no_whitepoint", "The mandatory media white point tag is missing.");
    if (const Tag* dsc = find("desc")) v.info.description = describe(d, n, *dsc);

    // model requirements
    const bool anyA2B = v.info.hasA2B0 || v.info.hasA2B1, anyB2A = v.info.hasB2A0 || v.info.hasB2A1;
    switch (v.info.dataSpace) {
        case IccSpace::Cmyk:
            if (!anyA2B) err(&v, "icc.cmyk_no_a2b", "A CMYK profile needs an A2B LUT.");
            if (asDestination && !anyB2A) err(&v, "icc.cmyk_no_b2a", "A CMYK output profile needs a B2A LUT.");
            break;
        case IccSpace::Rgb:
            if (!v.info.hasMatrixTrc && !anyA2B) err(&v, "icc.rgb_no_model", "An RGB profile needs matrix/TRC tags or an A2B LUT.");
            if (asDestination && !v.info.hasMatrixTrc && !anyB2A) err(&v, "icc.rgb_no_b2a", "An RGB output profile needs matrix/TRC tags or a B2A LUT.");
            break;
        case IccSpace::Gray:
            if (!v.info.hasGrayTrc && !anyA2B) err(&v, "icc.gray_no_model", "A gray profile needs a kTRC tag or an A2B LUT.");
            if (asDestination && !v.info.hasGrayTrc && !anyB2A) err(&v, "icc.gray_no_b2a", "A gray output profile needs a kTRC tag or a B2A LUT.");
            break;
        default: break;
    }
    v.ok = !hasErrors(v.issues);
    return v;
}

IccValidation validateIccProfile(const std::vector<std::uint8_t>& b, IccSpace required, bool asDestination) {
    return validateIccProfile(b.data(), b.size(), required, asDestination);
}

bool readIccFile(const std::string& path, std::vector<std::uint8_t>* bytes, std::vector<ExportIssue>* issues) {
    bytes->clear();
#if !defined(_WIN32)
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        issues->push_back({IssueSeverity::Error, "icc.read", "Cannot open the ICC profile."});
        return false;
    }
    const std::streamoff size = f.tellg();
    if (size < 0 || static_cast<std::uint64_t>(size) > kMaxIccProfileBytes) {
        issues->push_back({IssueSeverity::Error, "icc.too_large", "The ICC profile file exceeds the size limit."});
        return false;
    }
    bytes->resize(static_cast<std::size_t>(size));
    f.seekg(0);
    const bool ok = size == 0 || static_cast<bool>(f.read(reinterpret_cast<char*>(bytes->data()), size));
    if (!ok) issues->push_back({IssueSeverity::Error, "icc.read", "The ICC profile file could not be read completely."});
    return ok;
#else
    HANDLE h = CreateFileW(winLongPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        issues->push_back({IssueSeverity::Error, "icc.read", "Cannot open the ICC profile (Win32 error " + std::to_string(GetLastError()) + ")."});
        return false;
    }
    LARGE_INTEGER sz{};
    bool ok = GetFileSizeEx(h, &sz) != 0;
    if (ok && (sz.QuadPart < 0 || std::uint64_t(sz.QuadPart) > kMaxIccProfileBytes)) {
        CloseHandle(h);
        issues->push_back({IssueSeverity::Error, "icc.too_large", "The ICC profile file exceeds the size limit."});
        return false;
    }
    if (ok) {
        bytes->resize(static_cast<std::size_t>(sz.QuadPart));
        std::size_t done = 0;
        while (ok && done < bytes->size()) {
            DWORD got = 0;
            ok = ReadFile(h, bytes->data() + done, static_cast<DWORD>(std::min<std::size_t>(bytes->size() - done, 1u << 20)), &got, nullptr) != 0 && got > 0;
            done += got;
        }
        ok = ok && done == bytes->size();
    }
    CloseHandle(h);
    if (!ok) issues->push_back({IssueSeverity::Error, "icc.read", "The ICC profile file could not be read completely."});
    return ok;
#endif
}

}  // namespace pdffix::pexport
