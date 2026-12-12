// Test-only support for tiff_composite_export_test (Phase 8.2): an INDEPENDENT TIFF decoder, a tiny PDF builder and synthetic ICC profiles.
//
// The decoder shares no code with libtiff or with TiffWriter.cpp: it has its own IFD parser (classic and BigTIFF), LZW (TIFF/MSB, early change),
// PackBits, inflate (RFC 1950/1951) and horizontal predictor. Limits of independence: it is written by the same author as the writer, so a shared
// misreading of the TIFF specification could be common to both; the bytes are additionally checked with external readers outside CTest
// (see spikes/evidence/phase8_2/independent_decoders.md).
#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "MupdfContext.h"

extern "C" {
#include <mupdf/fitz.h>
}

namespace tt {

using Bytes = std::vector<std::uint8_t>;

// ------------------------------------------------------------------------------------------------------- inflate (RFC 1951)
struct BitReader {
    const std::uint8_t* d; size_t n; size_t pos = 0; std::uint32_t bitbuf = 0; int bitcnt = 0; bool err = false;
    BitReader(const std::uint8_t* p, size_t len) : d(p), n(len) {}
    int bit() {
        if (bitcnt == 0) {
            if (pos >= n) { err = true; return 0; }
            bitbuf = d[pos++]; bitcnt = 8;
        }
        int b = bitbuf & 1; bitbuf >>= 1; --bitcnt; return b;
    }
    std::uint32_t bits(int k) { std::uint32_t v = 0; for (int i = 0; i < k; ++i) v |= static_cast<std::uint32_t>(bit()) << i; return v; }
};
struct Huff { std::uint16_t count[16]; std::uint16_t symbol[288]; };
inline void buildHuff(Huff& h, const std::uint8_t* len, int n) {
    std::memset(h.count, 0, sizeof h.count);
    for (int i = 0; i < n; ++i) ++h.count[len[i]];
    std::uint16_t offs[16]; offs[1] = 0;
    for (int i = 1; i < 15; ++i) offs[i + 1] = static_cast<std::uint16_t>(offs[i] + h.count[i]);
    for (int i = 0; i < n; ++i) if (len[i]) h.symbol[offs[len[i]]++] = static_cast<std::uint16_t>(i);
}
inline int decodeSym(BitReader& br, const Huff& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; ++len) {
        code |= br.bit();
        int count = h.count[len];
        if (code - count < first) return h.symbol[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
        if (br.err) return -1;
    }
    return -1;
}
inline bool inflateRaw(BitReader& br, Bytes& out) {
    static const std::uint16_t lbase[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const std::uint16_t lext[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const std::uint16_t dbase[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const std::uint16_t dext[] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    int last;
    do {
        last = br.bit();
        int type = static_cast<int>(br.bits(2));
        if (br.err) return false;
        if (type == 0) {
            br.bitcnt = 0;
            if (br.pos + 4 > br.n) return false;
            unsigned len = br.d[br.pos] | (br.d[br.pos + 1] << 8);
            unsigned nlen = br.d[br.pos + 2] | (br.d[br.pos + 3] << 8);
            br.pos += 4;
            if ((len ^ 0xFFFF) != nlen || br.pos + len > br.n) return false;
            out.insert(out.end(), br.d + br.pos, br.d + br.pos + len);
            br.pos += len;
        } else if (type == 1 || type == 2) {
            Huff lit, dist;
            std::uint8_t lens[320];
            if (type == 1) {
                int i = 0;
                for (; i < 144; ++i) lens[i] = 8;
                for (; i < 256; ++i) lens[i] = 9;
                for (; i < 280; ++i) lens[i] = 7;
                for (; i < 288; ++i) lens[i] = 8;
                buildHuff(lit, lens, 288);
                for (i = 0; i < 30; ++i) lens[i] = 5;
                buildHuff(dist, lens, 30);
            } else {
                int nlen = static_cast<int>(br.bits(5)) + 257, ndist = static_cast<int>(br.bits(5)) + 1, ncode = static_cast<int>(br.bits(4)) + 4;
                if (nlen > 286 || ndist > 30) return false;
                static const std::uint8_t order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
                std::uint8_t cl[19] = {0};
                for (int i = 0; i < ncode; ++i) cl[order[i]] = static_cast<std::uint8_t>(br.bits(3));
                Huff ch; buildHuff(ch, cl, 19);
                int idx = 0;
                while (idx < nlen + ndist) {
                    int sym = decodeSym(br, ch);
                    if (sym < 0) return false;
                    if (sym < 16) lens[idx++] = static_cast<std::uint8_t>(sym);
                    else {
                        int rep, val = 0;
                        if (sym == 16) { if (idx == 0) return false; val = lens[idx - 1]; rep = 3 + static_cast<int>(br.bits(2)); }
                        else if (sym == 17) rep = 3 + static_cast<int>(br.bits(3));
                        else rep = 11 + static_cast<int>(br.bits(7));
                        if (idx + rep > nlen + ndist) return false;
                        while (rep--) lens[idx++] = static_cast<std::uint8_t>(val);
                    }
                }
                buildHuff(lit, lens, nlen);
                buildHuff(dist, lens + nlen, ndist);
            }
            for (;;) {
                int sym = decodeSym(br, lit);
                if (sym < 0) return false;
                if (sym < 256) out.push_back(static_cast<std::uint8_t>(sym));
                else if (sym == 256) break;
                else {
                    sym -= 257;
                    if (sym >= 29) return false;
                    int len = lbase[sym] + static_cast<int>(br.bits(lext[sym]));
                    int ds = decodeSym(br, dist);
                    if (ds < 0 || ds >= 30) return false;
                    size_t d = dbase[ds] + br.bits(dext[ds]);
                    if (d > out.size()) return false;
                    for (int i = 0; i < len; ++i) out.push_back(out[out.size() - d]);
                }
                if (br.err) return false;
            }
        } else return false;
    } while (!last);
    return !br.err;
}
inline bool zlibInflate(const std::uint8_t* p, size_t n, Bytes& out) {
    if (n < 6) return false;
    if (((p[0] << 8) | p[1]) % 31 != 0 || (p[0] & 0x0F) != 8) return false;
    BitReader br(p + 2, n - 2);
    return inflateRaw(br, out);
}

// ------------------------------------------------------------------------------------------------------- LZW (TIFF, MSB, early change)
inline bool lzwDecode(const std::uint8_t* p, size_t n, Bytes& out) {
    struct Ent { int prefix; std::uint8_t ch; int len; };
    std::vector<Ent> tab(4096);
    for (int i = 0; i < 256; ++i) tab[i] = {-1, static_cast<std::uint8_t>(i), 1};
    int next = 258, bits = 9, old = -1;
    std::uint32_t buf = 0; int have = 0; size_t pos = 0;
    auto read = [&](int k) -> int {
        while (have < k) { if (pos >= n) return -1; buf = (buf << 8) | p[pos++]; have += 8; }
        int v = static_cast<int>((buf >> (have - k)) & ((1u << k) - 1)); have -= k; return v;
    };
    auto emit = [&](int code) -> std::uint8_t {
        int len = tab[code].len; size_t base = out.size(); out.resize(base + len);
        int c = code;
        for (int i = len - 1; i >= 0; --i) { out[base + i] = tab[c].ch; c = tab[c].prefix; }
        return out[base];
    };
    for (;;) {
        int code = read(bits);
        if (code < 0) return false;          // missing EOI
        if (code == 257) return true;
        if (code == 256) {
            next = 258; bits = 9; old = -1;
            code = read(bits);
            if (code < 0) return false;
            if (code == 257) return true;
            if (code > 255) return false;
            out.push_back(static_cast<std::uint8_t>(code)); old = code; continue;
        }
        if (old < 0) return false;
        std::uint8_t first;
        if (code < next) {
            first = emit(code);
        } else if (code == next) {
            int c = old; while (tab[c].prefix >= 0) c = tab[c].prefix;
            first = tab[c].ch;
            emit(old); out.push_back(first);
        } else return false;
        if (next < 4096) { tab[next] = {old, first, tab[old].len + 1}; ++next; }
        if (next >= (1 << bits) - 1 && bits < 12) ++bits;
        old = code;
    }
}

inline bool packBitsDecode(const std::uint8_t* p, size_t n, size_t expect, Bytes& out) {
    size_t i = 0;
    while (i < n && out.size() < expect) {
        int c = static_cast<std::int8_t>(p[i++]);
        if (c >= 0) { size_t k = static_cast<size_t>(c) + 1; if (i + k > n) return false; out.insert(out.end(), p + i, p + i + k); i += k; }
        else if (c != -128) { size_t k = static_cast<size_t>(1 - c); if (i >= n) return false; out.insert(out.end(), k, p[i++]); }
    }
    return out.size() == expect;
}

// ------------------------------------------------------------------------------------------------------- TIFF structure
struct Tag { int type = 0; std::uint64_t count = 0; std::uint64_t valueOrOffset = 0; std::vector<std::uint64_t> values; std::string text; };
struct Ifd { std::map<int, Tag> tags; };
struct Tiff {
    bool ok = false; std::string error; bool big = false;
    Bytes data;
    std::vector<Ifd> ifds;
};

inline std::uint64_t rd(const Bytes& d, size_t off, int n) {
    std::uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | d[off + static_cast<size_t>(i)];
    return v;
}
inline int typeSize(int t) { switch (t) { case 1: case 2: case 6: case 7: return 1; case 3: case 8: return 2; case 4: case 9: case 11: case 13: return 4; case 5: case 10: case 12: case 16: case 17: case 18: return 8; default: return 0; } }

inline Tiff parseTiff(const Bytes& d) {
    Tiff t; t.data = d;
    auto fail = [&](const std::string& m) { t.ok = false; t.error = m; return t; };
    if (d.size() < 8) return fail("too short");
    if (!(d[0] == 'I' && d[1] == 'I')) return fail("not little-endian TIFF");
    const unsigned ver = static_cast<unsigned>(rd(d, 2, 2));
    std::uint64_t off;
    if (ver == 42) off = rd(d, 4, 4);
    else if (ver == 43) { if (d.size() < 16 || rd(d, 4, 2) != 8 || rd(d, 6, 2) != 0) return fail("bad BigTIFF header"); t.big = true; off = rd(d, 8, 8); }
    else return fail("bad version");
    std::vector<std::uint64_t> seen;
    while (off != 0) {
        for (auto s : seen) if (s == off) return fail("IFD loop");
        seen.push_back(off);
        if (seen.size() > 100000) return fail("too many IFDs");
        const size_t hdr = t.big ? 8 : 2, ent = t.big ? 20 : 12;
        if (off + hdr > d.size()) return fail("IFD offset beyond file");
        const std::uint64_t n = rd(d, static_cast<size_t>(off), static_cast<int>(hdr));
        if (off + hdr + n * ent + (t.big ? 8 : 4) > d.size()) return fail("IFD truncated");
        Ifd ifd;
        std::uint64_t prevTag = 0;
        for (std::uint64_t i = 0; i < n; ++i) {
            const size_t e = static_cast<size_t>(off + hdr + i * ent);
            const int tag = static_cast<int>(rd(d, e, 2));
            if (i > 0 && static_cast<std::uint64_t>(tag) <= prevTag) return fail("IFD tags not sorted");
            prevTag = static_cast<std::uint64_t>(tag);
            Tag tg; tg.type = static_cast<int>(rd(d, e + 2, 2));
            tg.count = rd(d, e + 4, t.big ? 8 : 4);
            const size_t vo = e + 4 + (t.big ? 8 : 4);
            const int ts = typeSize(tg.type);
            if (ts == 0) return fail("unknown field type");
            const std::uint64_t bytes = tg.count * static_cast<std::uint64_t>(ts);
            const std::uint64_t inl = t.big ? 8 : 4;
            size_t dataOff;
            if (bytes <= inl) dataOff = vo; else { dataOff = static_cast<size_t>(rd(d, vo, static_cast<int>(inl))); if (dataOff + bytes > d.size()) return fail("tag data beyond file"); }
            if (tg.type == 2) { tg.text.assign(reinterpret_cast<const char*>(&d[dataOff]), static_cast<size_t>(bytes)); while (!tg.text.empty() && tg.text.back() == 0) tg.text.pop_back(); }
            else if (tg.type == 7 || tg.type == 1) { if (tg.count <= 4096) for (std::uint64_t k = 0; k < tg.count; ++k) tg.values.push_back(d[dataOff + k]); tg.valueOrOffset = dataOff; }
            else if (tg.type == 5) { tg.values.push_back(rd(d, dataOff, 4)); tg.values.push_back(rd(d, dataOff + 4, 4)); }
            else { if (tg.count > 100000000) return fail("absurd count"); tg.values.reserve(static_cast<size_t>(tg.count)); for (std::uint64_t k = 0; k < tg.count; ++k) tg.values.push_back(rd(d, dataOff + static_cast<size_t>(k) * static_cast<size_t>(ts), ts)); }
            ifd.tags[tag] = std::move(tg);
        }
        t.ifds.push_back(std::move(ifd));
        off = rd(d, static_cast<size_t>(off + hdr + n * ent), t.big ? 8 : 4);
    }
    t.ok = !t.ifds.empty();
    if (!t.ok) t.error = "no IFD";
    return t;
}

inline std::uint64_t tagU(const Ifd& i, int tag, std::uint64_t def = 0) { auto it = i.tags.find(tag); return (it == i.tags.end() || it->second.values.empty()) ? def : it->second.values[0]; }
inline bool hasTag(const Ifd& i, int tag) { return i.tags.count(tag) != 0; }
inline double tagRational(const Ifd& i, int tag) { auto it = i.tags.find(tag); if (it == i.tags.end() || it->second.values.size() < 2 || it->second.values[1] == 0) return 0; return static_cast<double>(it->second.values[0]) / static_cast<double>(it->second.values[1]); }

/** Decodes one image to raw interleaved bytes (8-bit contig only). */
inline bool decodeImage(const Tiff& t, size_t ifdIndex, Bytes& out, std::string* err) {
    const Ifd& f = t.ifds.at(ifdIndex);
    auto bad = [&](const char* m) { if (err) *err = m; return false; };
    const std::uint64_t W = tagU(f, 256), H = tagU(f, 257), spp = tagU(f, 277, 1), bps = tagU(f, 258, 1), comp = tagU(f, 259, 1), rps = tagU(f, 278, H), planar = tagU(f, 284, 1), pred = tagU(f, 317, 1);
    if (bps != 8 || planar != 1 || W == 0 || H == 0 || rps == 0) return bad("unsupported layout");
    auto offs = f.tags.find(273), cnts = f.tags.find(279);
    if (offs == f.tags.end() || cnts == f.tags.end() || offs->second.values.size() != cnts->second.values.size()) return bad("missing strip tags");
    const std::uint64_t nStrips = (H + rps - 1) / rps;
    if (offs->second.values.size() != nStrips) return bad("strip count mismatch");
    const size_t rowBytes = static_cast<size_t>(W * spp);
    out.clear();
    out.reserve(rowBytes * static_cast<size_t>(H));
    for (std::uint64_t s = 0; s < nStrips; ++s) {
        const std::uint64_t o = offs->second.values[static_cast<size_t>(s)], c = cnts->second.values[static_cast<size_t>(s)];
        if (o + c > t.data.size()) return bad("strip beyond end of file");
        const std::uint64_t rows = std::min<std::uint64_t>(rps, H - s * rps);
        const size_t expect = static_cast<size_t>(rows) * rowBytes;
        Bytes raw;
        const std::uint8_t* p = &t.data[static_cast<size_t>(o)];
        if (comp == 1) { if (c < expect) return bad("short strip"); raw.assign(p, p + expect); }
        else if (comp == 5) { if (!lzwDecode(p, static_cast<size_t>(c), raw)) return bad("LZW error"); }
        else if (comp == 8 || comp == 32946) { if (!zlibInflate(p, static_cast<size_t>(c), raw)) return bad("inflate error"); }
        else if (comp == 32773) { if (!packBitsDecode(p, static_cast<size_t>(c), expect, raw)) return bad("PackBits error"); }
        else return bad("unsupported compression");
        if (raw.size() != expect) return bad("decoded strip size mismatch");
        if (pred == 2) {
            for (std::uint64_t r = 0; r < rows; ++r) {
                std::uint8_t* row = raw.data() + static_cast<size_t>(r) * rowBytes;
                for (size_t x = static_cast<size_t>(spp); x < rowBytes; ++x) row[x] = static_cast<std::uint8_t>(row[x] + row[x - static_cast<size_t>(spp)]);
            }
        } else if (pred != 1) return bad("unsupported predictor");
        out.insert(out.end(), raw.begin(), raw.end());
    }
    return out.size() == rowBytes * static_cast<size_t>(H);
}

inline Bytes readFile(const std::string& path) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// ------------------------------------------------------------------------------------------------------- minimal PDF builder
struct MiniPdf {
    std::vector<std::string> objs;  // object n is objs[n-1]
    MiniPdf() { objs.push_back(""); }  // object 1 = /Pages (patched in build)
    int add(const std::string& body) { objs.push_back(body); return static_cast<int>(objs.size()); }
    int stream(const std::string& dictExtra, const std::string& data) {
        std::ostringstream o;
        o << "<< " << dictExtra << " /Length " << data.size() << " >>\nstream\n" << data << "\nendstream";
        return add(o.str());
    }
    int page(const std::string& content, const std::string& resources = "", const std::string& boxes = "/MediaBox [0 0 200 200]", const std::string& extra = "") {
        int c = stream("", content);
        std::ostringstream o;
        o << "<< /Type /Page /Parent 1 0 R " << boxes << " /Contents " << c << " 0 R /Resources << " << resources << " >> " << extra << " >>";
        kids.push_back(add(o.str()));
        return kids.back();
    }
    std::vector<int> kids;
    std::string rootExtra;
    std::string build() {
        std::ostringstream k;
        for (int x : kids) k << x << " 0 R ";
        objs[0] = "<< /Type /Pages /Kids [" + k.str() + "] /Count " + std::to_string(kids.size()) + " >>";
        const int root = add("<< /Type /Catalog /Pages 1 0 R " + rootExtra + " >>");
        std::string out = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
        std::vector<size_t> off;
        for (size_t i = 0; i < objs.size(); ++i) {
            off.push_back(out.size());
            out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
        }
        const size_t x = out.size();
        out += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
        for (size_t o : off) { char b[32]; std::snprintf(b, sizeof b, "%010zu 00000 n \n", o); out += b; }
        out += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root " + std::to_string(root) + " 0 R >>\nstartxref\n" + std::to_string(x) + "\n%%EOF\n";
        return out;
    }
};

inline std::string sepCs(const std::string& name, const std::string& c1 /* "0 0.5 0.5 0" */) {
    std::string n; for (char c : name) { if (c == ' ') n += "#20"; else n += c; }
    return "[/Separation /" + n + " /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [" + c1 + "] /N 1 >>]";
}

// ------------------------------------------------------------------------------------------------------- synthetic ICC profiles
inline void be32(Bytes& b, std::uint32_t v) { b.push_back(v >> 24); b.push_back(v >> 16); b.push_back(v >> 8); b.push_back(v); }
inline void be16(Bytes& b, std::uint16_t v) { b.push_back(v >> 8); b.push_back(v); }
inline std::int32_t s15(double v) { return static_cast<std::int32_t>(std::lround(v * 65536.0)); }
struct IccTag { char sig[5]; Bytes data; };

inline Bytes makeIcc(const char* cls, const char* space, const char* pcs, const std::vector<IccTag>& tags) {
    Bytes body;
    const size_t tableLen = 4 + tags.size() * 12;
    std::vector<std::pair<size_t, size_t>> loc;
    size_t cur = 128 + tableLen;
    for (auto& t : tags) {
        while (cur % 4) { body.push_back(0); ++cur; }
        loc.push_back({cur, t.data.size()});
        body.insert(body.end(), t.data.begin(), t.data.end()); cur += t.data.size();
    }
    while (cur % 4) { body.push_back(0); ++cur; }
    Bytes h; be32(h, static_cast<std::uint32_t>(cur)); be32(h, 0);
    be32(h, 0x02400000);
    h.insert(h.end(), cls, cls + 4); h.insert(h.end(), space, space + 4); h.insert(h.end(), pcs, pcs + 4);
    for (int i = 0; i < 6; ++i) be16(h, i == 0 ? 2024 : i < 3 ? 1 : 0);
    h.push_back('a'); h.push_back('c'); h.push_back('s'); h.push_back('p');
    be32(h, 0x4D534654); be32(h, 0); be32(h, 0); be32(h, 0); be32(h, 0); be32(h, 0); be32(h, 0);  // platform, flags, manuf, model, attrs(8)
    be32(h, 0);                                                                                    // intent
    be32(h, static_cast<std::uint32_t>(s15(0.9642))); be32(h, static_cast<std::uint32_t>(s15(1.0))); be32(h, static_cast<std::uint32_t>(s15(0.8249)));
    be32(h, 0);
    h.resize(128, 0);
    be32(h, static_cast<std::uint32_t>(tags.size()));
    for (size_t i = 0; i < tags.size(); ++i) { h.insert(h.end(), tags[i].sig, tags[i].sig + 4); be32(h, static_cast<std::uint32_t>(loc[i].first)); be32(h, static_cast<std::uint32_t>(loc[i].second)); }
    h.insert(h.end(), body.begin(), body.end());
    return h;
}
inline Bytes xyzTag(double x, double y, double z) { Bytes b = {'X','Y','Z',' ',0,0,0,0}; be32(b, static_cast<std::uint32_t>(s15(x))); be32(b, static_cast<std::uint32_t>(s15(y))); be32(b, static_cast<std::uint32_t>(s15(z))); return b; }
inline Bytes gammaTag(double g) { Bytes b = {'c','u','r','v',0,0,0,0}; be32(b, 1); be16(b, static_cast<std::uint16_t>(std::lround(g * 256.0))); return b; }
inline Bytes descTag(const std::string& s) { Bytes b = {'d','e','s','c',0,0,0,0}; be32(b, static_cast<std::uint32_t>(s.size() + 1)); b.insert(b.end(), s.begin(), s.end()); b.push_back(0); for (int i = 0; i < 4 + 4 + 67; ++i) b.push_back(0); return b; }
inline Bytes textTag(const std::string& s) { Bytes b = {'t','e','x','t',0,0,0,0}; b.insert(b.end(), s.begin(), s.end()); b.push_back(0); return b; }

/** RGB matrix/TRC profile with sRGB (D50-adapted) primaries and a pure power-law TRC. */
inline Bytes makeRgbMatrixProfile(double gamma, const std::string& name = "LX test RGB") {
    return makeIcc("mntr", "RGB ", "XYZ ", {
        {"desc", descTag(name)}, {"cprt", textTag("public domain test profile")}, {"wtpt", xyzTag(0.9642, 1.0, 0.8249)},
        {"rXYZ", xyzTag(0.4360747, 0.2225045, 0.0139322)}, {"gXYZ", xyzTag(0.3850649, 0.7168786, 0.0971045)}, {"bXYZ", xyzTag(0.1430804, 0.0606169, 0.7141733)},
        {"rTRC", gammaTag(gamma)}, {"gTRC", gammaTag(gamma)}, {"bTRC", gammaTag(gamma)}});
}
inline Bytes makeGrayProfile(double gamma, const std::string& name = "LX test Gray") {
    return makeIcc("mntr", "GRAY", "XYZ ", {{"desc", descTag(name)}, {"cprt", textTag("public domain test profile")}, {"wtpt", xyzTag(0.9642, 1.0, 0.8249)}, {"kTRC", gammaTag(gamma)}});
}
/** Minimal CMYK output profile: 8-bit mft1 A2B0 (2^4 grid, Lab PCS) and B2A0 (2^3 grid). Valid structure; colorimetrically crude by design. */
inline Bytes makeCmykProfile(const std::string& name = "LX test CMYK") {
    auto lutHeader = [](const char* sig, int in, int out, int grid) {
        Bytes b(sig, sig + 4); be32(b, 0);
        b.push_back(static_cast<std::uint8_t>(in)); b.push_back(static_cast<std::uint8_t>(out)); b.push_back(static_cast<std::uint8_t>(grid)); b.push_back(0);
        const double id[9] = {1,0,0,0,1,0,0,0,1};
        for (double v : id) be32(b, static_cast<std::uint32_t>(s15(v)));
        return b;
    };
    auto ramp = [](Bytes& b, int tables) { for (int t = 0; t < tables; ++t) for (int i = 0; i < 256; ++i) b.push_back(static_cast<std::uint8_t>(i)); };
    // A2B0: CMYK -> Lab (legacy 8-bit Lab: L = v*100/255, a/b = v-128)
    Bytes a2b = lutHeader("mft1", 4, 3, 2); ramp(a2b, 4);
    for (int c = 0; c < 2; ++c) for (int m = 0; m < 2; ++m) for (int y = 0; y < 2; ++y) for (int k = 0; k < 2; ++k) {
        double r = (1 - 0.9 * c) * (1 - 0.0 * m) , g = (1 - 0.9 * m), b2 = (1 - 0.9 * y);
        double L = 100.0 * (0.30 * r + 0.59 * g + 0.11 * b2) * (1 - 0.95 * k);
        double A = 60.0 * (m - c) * 0.5 + 0.0, B = 60.0 * (y - 0.5 * c) * 0.5;
        a2b.push_back(static_cast<std::uint8_t>(std::lround(std::clamp(L * 255.0 / 100.0, 0.0, 255.0))));
        a2b.push_back(static_cast<std::uint8_t>(std::lround(std::clamp(A + 128.0, 0.0, 255.0))));
        a2b.push_back(static_cast<std::uint8_t>(std::lround(std::clamp(B + 128.0, 0.0, 255.0))));
    }
    ramp(a2b, 3);
    // B2A0: Lab -> CMYK (2^3 grid, crude)
    Bytes b2a = lutHeader("mft1", 3, 4, 2); ramp(b2a, 3);
    for (int L = 0; L < 2; ++L) for (int A = 0; A < 2; ++A) for (int B = 0; B < 2; ++B) {
        b2a.push_back(static_cast<std::uint8_t>(A ? 0 : 128)); b2a.push_back(static_cast<std::uint8_t>(A ? 128 : 0)); b2a.push_back(static_cast<std::uint8_t>(B ? 128 : 0));
        b2a.push_back(static_cast<std::uint8_t>(L ? 0 : 255));
    }
    ramp(b2a, 4);
    return makeIcc("prtr", "CMYK", "Lab ", {{"desc", descTag(name)}, {"cprt", textTag("public domain test profile")}, {"wtpt", xyzTag(0.9642, 1.0, 0.8249)},
                                           {"A2B0", a2b}, {"B2A0", b2a}});
}

}  // namespace tt

// ===================================================================================================== CCITT Group 4 (T.6)
// Independent decoding of the plate output's G4 strips, through MuPDF's own fax decoder (fz_open_faxd, source/
// fitz/filter-fax.c) - a decoding path with no code in common with the libtiff writer. Bit-order notes, all verified
// against libtiff 4.7.2 outputs and MuPDF (see spikes/evidence/phase8_3/g4_bitorder_investigation.txt):
//   * libtiff's fax codec consumes and emits both code stream and raster samples LSB-first per byte, regardless of
//     the file's FillOrder tag; our writer therefore tags G4 files FillOrder 2 (see TiffWriter.cpp).
//   * A canonical MSB-first T.6 stream for faxd is the per-byte reversal of the strip.
//   * faxd outputs the writer's MSB-first-packed rows 1:1 (verified for full and partial bytes, both photometrics).
namespace tt {
namespace {

/** Byte-reverses each byte (bit 7 <-> bit 0): a FillOrder 2 strip becomes the canonical MSB-first T.6 stream. */
inline Bytes reverseBytes(const Bytes& in) {
    Bytes out(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        std::uint8_t b = in[i];
        b = static_cast<std::uint8_t>(((b & 0x55) << 1) | ((b & 0xAA) >> 1));
        b = static_cast<std::uint8_t>(((b & 0x33) << 2) | ((b & 0xCC) >> 2));
        b = static_cast<std::uint8_t>(((b & 0x0F) << 4) | ((b & 0xF0) >> 4));
        out[i] = b;
    }
    return out;
}

}  // namespace

/** MuPDF prints every caught fax error to stderr by default. The negative controls below provoke errors on purpose,
 *  and g4Decode reports them through its return value and `err`, so the decoder context stays quiet. */
inline void g4SilentCallback(void*, const char*) {}

/**
 * Decodes a libtiff-produced CCITT Group 4 strip (FillOrder 2, `height` rows of `width` pixels) into packed rows
 * (MSB first, bit 7 = leftmost) exactly as the writer was given them. Returns false on any decode error.
 * fz_try discipline: only POD locals are alive across the try; results leave through out-parameters.
 */
inline bool g4Decode(const std::uint8_t* data, size_t n, std::uint32_t width, std::uint32_t height,
                     Bytes& outRows, std::string* err = nullptr, bool reverseStrip = true) {
    if (width == 0 || height == 0) { if (err) *err = "empty image"; return false; }
    const size_t rowBytes = (static_cast<size_t>(width) + 7) / 8;
    const size_t expect = rowBytes * height;
    // reverseStrip=false is the NEGATIVE control: a FillOrder 2 strip is bit-reversed by libtiff on write, so feeding it
    // to a canonical (MSB-first) fax decoder without undoing that reversal must not reproduce the packed input.
    const Bytes canonical = reverseStrip ? reverseBytes(Bytes(data, data + n)) : Bytes(data, data + n);

    struct FaxCtx {
        fz_context* ctx = nullptr;
        ~FaxCtx() { if (ctx) fz_drop_context(ctx); }
    };
    FaxCtx fc;
    fc.ctx = pdffix::newMupdfContext(1 << 20);  // tiny store: the filter allocates almost nothing
    if (!fc.ctx) { if (err) *err = "no MuPDF context for the fax decoder"; return false; }
    fz_set_error_callback(fc.ctx, g4SilentCallback, nullptr);
    fz_set_warning_callback(fc.ctx, g4SilentCallback, nullptr);

    std::unique_ptr<std::uint8_t[]> decoded(new std::uint8_t[expect + 16]());
    fz_stream* chain = nullptr;
    fz_stream* fax = nullptr;
    size_t got = 0;
    bool truncated = false;
    fz_var(chain);
    fz_var(fax);
    fz_try(fc.ctx) {
        chain = fz_open_memory(fc.ctx, canonical.data(), canonical.size());
        fax = fz_open_faxd(fc.ctx, chain,
                           -1,                        // k: Group 4 (2-D MMR)
                           0, 0,                      // no EOL markers, no byte alignment (libtiff G4 output)
                           static_cast<int>(width), static_cast<int>(height),
                           0,                         // no end-of-block handling; we stop after `height` rows
                           1);                        // black_is_1: output bit 1 = black, matching our storage
        while (got < expect + 16) {
            const int c = fz_read_byte(fc.ctx, fax);
            if (c == EOF) break;
            decoded[got++] = static_cast<std::uint8_t>(c);
        }
        if (got < expect) truncated = true;
    }
    fz_always(fc.ctx) {
        fz_drop_stream(fc.ctx, fax);
        fz_drop_stream(fc.ctx, chain);
    }
    fz_catch(fc.ctx) {
        if (err) *err = std::string("faxd: ") + fz_caught_message(fc.ctx);
        return false;
    }
    if (truncated) {
        if (err) *err = "fax stream ended after " + std::to_string(got) + " of " + std::to_string(expect) + " bytes";
        return false;
    }
    outRows.assign(decoded.get(), decoded.get() + expect);  // faxd output = the writer's MSB-packed rows, 1:1
    return true;
}

/** Unpacks packed 1-bit rows (MSB first, bit 7 = leftmost) into one byte 0/1 per pixel. */
inline void unpack1Bit(const std::uint8_t* packed, std::uint32_t width, std::uint32_t rows, std::vector<std::uint8_t>& out) {
    const std::size_t rowBytes = (static_cast<std::size_t>(width) + 7) / 8;
    out.assign(static_cast<size_t>(width) * rows, 0);
    for (std::uint32_t r = 0; r < rows; ++r)
        for (std::uint32_t x = 0; x < width; ++x) {
            const unsigned bit = (packed[static_cast<std::size_t>(r) * rowBytes + (x >> 3)] >> (7 - (x & 7))) & 1u;
            out[static_cast<std::size_t>(r) * width + x] = static_cast<std::uint8_t>(bit);
        }
}

}  // namespace tt
