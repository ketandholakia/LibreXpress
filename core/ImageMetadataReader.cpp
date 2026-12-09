// Phase 7.3 image resource metadata. See ImageMetadataReader.h for the contract.
#include "ImageMetadataReader.h"

#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#endif

namespace pdffix::imgmeta {

// =============================================================================================
// Pure helpers
// =============================================================================================

std::string canonicalFilterName(const std::string& n) {
    static const struct {
        const char* shortName;
        const char* fullName;
    } kMap[] = {{"AHx", "ASCIIHexDecode"},  {"A85", "ASCII85Decode"}, {"LZW", "LZWDecode"},
                {"Fl", "FlateDecode"},      {"RL", "RunLengthDecode"}, {"CCF", "CCITTFaxDecode"},
                {"DCT", "DCTDecode"}};
    for (const auto& e : kMap)
        if (n == e.shortName) return e.fullName;
    return n;
}

FilterClass filterClass(const std::string& n) {
    if (n == "ASCIIHexDecode" || n == "ASCII85Decode" || n == "LZWDecode" || n == "FlateDecode" || n == "RunLengthDecode")
        return FilterClass::Generic;
    if (n == "DCTDecode") return FilterClass::Dct;
    if (n == "JPXDecode") return FilterClass::Jpx;
    if (n == "CCITTFaxDecode") return FilterClass::Ccitt;
    if (n == "JBIG2Decode") return FilterClass::Jbig2;
    if (n == "Crypt") return FilterClass::Crypt;
    return FilterClass::Unknown;
}

Meta<std::string> encodingOfChain(const std::vector<std::string>& chain) {
    std::string codec = "raw";
    for (const std::string& f : chain) {
        switch (filterClass(f)) {
            case FilterClass::Generic: break;
            case FilterClass::Dct: codec = "jpeg"; break;
            case FilterClass::Jpx: codec = "jpx"; break;
            case FilterClass::Ccitt: codec = "ccitt"; break;
            case FilterClass::Jbig2: codec = "jbig2"; break;
            case FilterClass::Crypt:
                return Meta<std::string>::unsupported("Crypt filter: the stored data is not interpreted");
            case FilterClass::Unknown:
                return Meta<std::string>::unsupported("filter /" + f + " is not a PDF 2.0 image filter");
        }
    }
    return Meta<std::string>::known(codec);
}

Meta<long long> decodedImageBytes(long long w, long long h, long long bpc, long long comps) {
    if (w <= 0 || h <= 0) return Meta<long long>::malformed("non-positive image size");
    if (bpc != 1 && bpc != 2 && bpc != 4 && bpc != 8 && bpc != 16)
        return Meta<long long>::malformed("bits per component is not 1, 2, 4, 8 or 16");
    if (comps <= 0) return Meta<long long>::unavailable(MetaReason::Other, "component count unknown");
    const unsigned long long kLimit = static_cast<unsigned long long>(LLONG_MAX);
    // Each factor is bounded before it is multiplied: w <= 2^31, bpc <= 16, comps <= 2^31 would still fit 2^63 only
    // pairwise, so check every step explicitly.
    unsigned long long bits = static_cast<unsigned long long>(w);
    const unsigned long long factors[2] = {static_cast<unsigned long long>(bpc), static_cast<unsigned long long>(comps)};
    for (unsigned long long f : factors) {
        if (bits > kLimit / f) return Meta<long long>::malformed("size overflows 63 bits");
        bits *= f;
    }
    const unsigned long long row = bits / 8 + (bits % 8 ? 1 : 0);
    if (row > kLimit / static_cast<unsigned long long>(h)) return Meta<long long>::malformed("size overflows 63 bits");
    return Meta<long long>::known(static_cast<long long>(row * static_cast<unsigned long long>(h)));
}

#if PDFFIX_HAVE_MUPDF

namespace {

// =============================================================================================
// MuPDF part: POD records. Field state: 0 absent, 1 ok, 2 wrong type, 3 out of range / invalid.
// =============================================================================================

struct RawField {
    int st;
    long long v;
};

constexpr int kNameCap = 40;
constexpr int kParmCap = 120;
constexpr int kDetailCap = 220;

struct RawImageDict {
    int status;  // 0 ok; 1 xref out of range; 2 object could not be loaded; 3 not a stream; 4 not an image
    int gen, genOk;
    RawField width, height, bpc, length, smaskInData;
    int imageMaskSt;  // 0 absent, 1 ok, 2 wrong type
    int imageMask;
    int interpolateSt, interpolate;
    int intentSt;
    char intent[kNameCap];
    // filters
    int filterSt;  // 0 absent, 1 ok, 2 wrong type, 3 invalid entry or too many
    int nFilters;
    char filters[kMaxFilters][kNameCap];
    int parmsSt;  // 0 absent, 1 ok, 2 wrong type, 3 does not match the filter chain
    char parms[kMaxFilters][kParmCap];
    // colour space
    int csSt;  // 0 absent, 1 ok, 2 wrong type, 3 invalid or too deep, 4 unresolved name
    int csComps;
    char csName[kNameCap];
    char csDetail[kDetailCap];
    // decode
    int decodeSt;  // 0 absent, 1 ok, 2 wrong type, 3 too many / non-numeric
    int nDecode;
    double decode[kMaxDecodeValues];
    // mask
    int maskKind;  // 0 none, 1 SMask, 2 explicit /Mask stream, 3 colour key array, 4 SMaskInData only
    int maskSt;    // 1 ok, 2 wrong type, 3 circular, 4 colour-key array invalid
    int colorKeyLen;
    int maskHasOwnMask;
    int matteSt;  // 0 absent, 1 present
    char maskNote[96];
    RawField mWidth, mHeight, mBpc;
};

void copyStr(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    std::snprintf(dst, cap, "%s", src ? src : "");
}

void rdInt(fz_context* ctx, pdf_obj* d, pdf_obj* k1, pdf_obj* k2, RawField* f, long long lo, long long hi) {
    f->st = 0;
    f->v = 0;
    pdf_obj* o = k2 ? pdf_dict_geta(ctx, d, k1, k2) : pdf_dict_get(ctx, d, k1);
    if (!o || pdf_is_null(ctx, o)) return;
    if (!pdf_is_int(ctx, o)) {
        f->st = 2;
        return;
    }
    f->v = pdf_to_int64(ctx, o);
    f->st = (f->v < lo || f->v > hi) ? 3 : 1;
}

/** Colour space description. Returns the state code of RawImageDict::csSt. POD locals only. */
int rdColorSpace(fz_context* ctx, pdf_obj* cs, int depth, char* name, size_t nameCap, char* detail, size_t detCap, int* comps) {
    *comps = 0;
    name[0] = detail[0] = '\0';
    if (depth > kMaxColorSpaceDepth) return 3;
    if (!cs || pdf_is_null(ctx, cs)) return 0;
    if (pdf_is_name(ctx, cs)) {
        const char* n = pdf_to_name(ctx, cs);
        if (!std::strcmp(n, "DeviceGray") || !std::strcmp(n, "G")) {
            copyStr(name, nameCap, "DeviceGray");
            *comps = 1;
        } else if (!std::strcmp(n, "DeviceRGB") || !std::strcmp(n, "RGB")) {
            copyStr(name, nameCap, "DeviceRGB");
            *comps = 3;
        } else if (!std::strcmp(n, "DeviceCMYK") || !std::strcmp(n, "CMYK")) {
            copyStr(name, nameCap, "DeviceCMYK");
            *comps = 4;
        } else if (!std::strcmp(n, "Pattern")) {
            copyStr(name, nameCap, "Pattern");
            return 3;  // not valid for an image
        } else {
            copyStr(name, nameCap, n);
            return 4;  // a resource name: an image XObject must name a device space or use an array
        }
        copyStr(detail, detCap, name);
        return 1;
    }
    if (!pdf_is_array(ctx, cs)) return 2;
    const int len = pdf_array_len(ctx, cs);
    if (len < 1) return 3;
    pdf_obj* head = pdf_array_get(ctx, cs, 0);
    if (!pdf_is_name(ctx, head)) return 3;
    const char* h = pdf_to_name(ctx, head);
    copyStr(name, nameCap, h);
    char subName[kNameCap];
    char subDetail[kDetailCap];
    int subComps = 0;
    if (!std::strcmp(h, "CalGray")) {
        *comps = 1;
        copyStr(detail, detCap, "CalGray");
        return 1;
    }
    if (!std::strcmp(h, "CalRGB") || !std::strcmp(h, "Lab")) {
        *comps = 3;
        copyStr(detail, detCap, h);
        return 1;
    }
    if (!std::strcmp(h, "DeviceGray") || !std::strcmp(h, "DeviceRGB") || !std::strcmp(h, "DeviceCMYK") ||
        !std::strcmp(h, "G") || !std::strcmp(h, "RGB") || !std::strcmp(h, "CMYK")) {
        const int r = rdColorSpace(ctx, head, depth + 1, name, nameCap, detail, detCap, comps);
        return r;
    }
    if (!std::strcmp(h, "ICCBased")) {
        if (len < 2) return 3;
        pdf_obj* stm = pdf_array_get(ctx, cs, 1);
        if (!pdf_is_dict(ctx, stm)) return 3;
        pdf_obj* n = pdf_dict_get(ctx, stm, PDF_NAME(N));
        if (!n || !pdf_is_int(ctx, n)) return 3;
        const int N = pdf_to_int(ctx, n);
        if (N != 1 && N != 3 && N != 4) return 3;
        *comps = N;
        pdf_obj* alt = pdf_dict_get(ctx, stm, PDF_NAME(Alternate));
        if (alt && !pdf_is_null(ctx, alt)) {
            if (rdColorSpace(ctx, alt, depth + 1, subName, sizeof subName, subDetail, sizeof subDetail, &subComps) == 1)
                std::snprintf(detail, detCap, "ICCBased(N=%d, Alternate=%s)", N, subDetail);
            else
                std::snprintf(detail, detCap, "ICCBased(N=%d, Alternate=invalid)", N);
        } else {
            std::snprintf(detail, detCap, "ICCBased(N=%d)", N);
        }
        return 1;
    }
    if (!std::strcmp(h, "Indexed") || !std::strcmp(h, "I")) {
        if (len < 4) return 3;
        copyStr(name, nameCap, "Indexed");
        pdf_obj* hv = pdf_array_get(ctx, cs, 2);
        if (!hv || !pdf_is_int(ctx, hv)) return 3;
        const int hival = pdf_to_int(ctx, hv);
        if (hival < 0 || hival > 255) return 3;
        pdf_obj* base = pdf_array_get(ctx, cs, 1);
        const int r = rdColorSpace(ctx, base, depth + 1, subName, sizeof subName, subDetail, sizeof subDetail, &subComps);
        if (r != 1 || !std::strcmp(subName, "Indexed") || !std::strcmp(subName, "Pattern")) return 3;
        *comps = 1;
        std::snprintf(detail, detCap, "Indexed(base=%s, hival=%d)", subDetail, hival);
        return 1;
    }
    if (!std::strcmp(h, "Separation")) {
        if (len < 4) return 3;
        pdf_obj* nm = pdf_array_get(ctx, cs, 1);
        if (!pdf_is_name(ctx, nm)) return 3;
        const int r = rdColorSpace(ctx, pdf_array_get(ctx, cs, 2), depth + 1, subName, sizeof subName, subDetail, sizeof subDetail, &subComps);
        if (r != 1) return 3;
        *comps = 1;
        std::snprintf(detail, detCap, "Separation(name=%.60s, alt=%s)", pdf_to_name(ctx, nm), subDetail);
        return 1;
    }
    if (!std::strcmp(h, "DeviceN")) {
        if (len < 4) return 3;
        pdf_obj* names = pdf_array_get(ctx, cs, 1);
        if (!pdf_is_array(ctx, names)) return 3;
        const int n = pdf_array_len(ctx, names);
        if (n < 1 || n > 32) return 3;
        const int r = rdColorSpace(ctx, pdf_array_get(ctx, cs, 2), depth + 1, subName, sizeof subName, subDetail, sizeof subDetail, &subComps);
        if (r != 1) return 3;
        *comps = n;
        std::snprintf(detail, detCap, "DeviceN(n=%d, alt=%s)", n, subDetail);
        return 1;
    }
    return 3;  // unknown family
}

void appendParm(fz_context* ctx, pdf_obj* dict, const char* key, char* out, size_t cap) {
    pdf_obj* v = pdf_dict_gets(ctx, dict, key);
    if (!v || pdf_is_null(ctx, v)) return;
    char item[64];
    if (pdf_is_int(ctx, v)) std::snprintf(item, sizeof item, "%s=%lld", key, static_cast<long long>(pdf_to_int64(ctx, v)));
    else if (pdf_is_bool(ctx, v)) std::snprintf(item, sizeof item, "%s=%s", key, pdf_to_bool(ctx, v) ? "true" : "false");
    else if (pdf_is_real(ctx, v)) std::snprintf(item, sizeof item, "%s=%g", key, static_cast<double>(pdf_to_real(ctx, v)));
    else if (pdf_is_indirect(ctx, v)) std::snprintf(item, sizeof item, "%s=obj %d", key, pdf_to_num(ctx, v));
    else std::snprintf(item, sizeof item, "%s=?", key);
    const size_t used = std::strlen(out);
    if (used + std::strlen(item) + 2 >= cap) return;  // bounded: drop what does not fit
    std::snprintf(out + used, cap - used, "%s%s", used ? ";" : "", item);
}

void rdParmsDict(fz_context* ctx, pdf_obj* d, char* out, size_t cap) {
    out[0] = '\0';
    if (!d || !pdf_is_dict(ctx, d)) return;
    static const char* const kKeys[] = {"Predictor", "Colors", "BitsPerComponent", "Columns", "EarlyChange", "K", "Rows",
                                        "BlackIs1", "EncodedByteAlign", "EndOfLine", "EndOfBlock",
                                        "DamagedRowsBeforeError", "ColorTransform", "JBIG2Globals"};
    for (const char* k : kKeys) appendParm(ctx, d, k, out, cap);
}

/** The whole dictionary read of one image XObject. Everything inside one fz_try; POD locals only. */
void readDictionary(fz_context* ctx, pdf_document* doc, int xref, RawImageDict* r) {
    std::memset(r, 0, sizeof(*r));
    pdf_obj* obj = nullptr;
    fz_var(obj);
    if (xref <= 0 || xref >= pdf_xref_len(ctx, doc)) {
        r->status = 1;
        return;
    }
    fz_try(ctx) {
        if (!pdf_obj_num_is_stream(ctx, doc, xref)) {
            r->status = 3;
        } else {
            obj = pdf_load_object(ctx, doc, xref);
            pdf_obj* sub = pdf_dict_get(ctx, obj, PDF_NAME(Subtype));
            if (!pdf_name_eq(ctx, sub, PDF_NAME(Image))) {
                r->status = 4;
            } else {
                pdf_xref_entry* e = pdf_get_xref_entry_no_null(ctx, doc, xref);
                if (e) {
                    r->gen = e->gen;
                    r->genOk = 1;
                }
                rdInt(ctx, obj, PDF_NAME(Width), PDF_NAME(W), &r->width, 1, INT_MAX);
                rdInt(ctx, obj, PDF_NAME(Height), PDF_NAME(H), &r->height, 1, INT_MAX);
                rdInt(ctx, obj, PDF_NAME(BitsPerComponent), PDF_NAME(BPC), &r->bpc, 1, 16);
                rdInt(ctx, obj, PDF_NAME(Length), nullptr, &r->length, 0, LLONG_MAX);
                rdInt(ctx, obj, PDF_NAME(SMaskInData), nullptr, &r->smaskInData, 0, 2);

                pdf_obj* im = pdf_dict_geta(ctx, obj, PDF_NAME(ImageMask), PDF_NAME(IM));
                if (im && !pdf_is_null(ctx, im)) {
                    if (pdf_is_bool(ctx, im)) {
                        r->imageMaskSt = 1;
                        r->imageMask = pdf_to_bool(ctx, im);
                    } else {
                        r->imageMaskSt = 2;
                    }
                }
                pdf_obj* ip = pdf_dict_geta(ctx, obj, PDF_NAME(Interpolate), PDF_NAME(I));
                if (ip && !pdf_is_null(ctx, ip)) {
                    if (pdf_is_bool(ctx, ip)) {
                        r->interpolateSt = 1;
                        r->interpolate = pdf_to_bool(ctx, ip);
                    } else {
                        r->interpolateSt = 2;
                    }
                }
                pdf_obj* in = pdf_dict_get(ctx, obj, PDF_NAME(Intent));
                if (in && !pdf_is_null(ctx, in)) {
                    if (pdf_is_name(ctx, in)) {
                        r->intentSt = 1;
                        copyStr(r->intent, sizeof r->intent, pdf_to_name(ctx, in));
                    } else {
                        r->intentSt = 2;
                    }
                }

                // ---- filters
                pdf_obj* f = pdf_dict_geta(ctx, obj, PDF_NAME(Filter), PDF_NAME(F));
                if (f && !pdf_is_null(ctx, f)) {
                    if (pdf_is_name(ctx, f)) {
                        r->filterSt = 1;
                        r->nFilters = 1;
                        copyStr(r->filters[0], kNameCap, pdf_to_name(ctx, f));
                    } else if (pdf_is_array(ctx, f)) {
                        const int n = pdf_array_len(ctx, f);
                        r->filterSt = 1;
                        if (n > kMaxFilters) {
                            r->filterSt = 3;
                        } else {
                            for (int i = 0; i < n; ++i) {
                                pdf_obj* fi = pdf_array_get(ctx, f, i);
                                if (!pdf_is_name(ctx, fi)) {
                                    r->filterSt = 3;
                                    break;
                                }
                                copyStr(r->filters[i], kNameCap, pdf_to_name(ctx, fi));
                                r->nFilters = i + 1;
                            }
                        }
                    } else {
                        r->filterSt = 2;
                    }
                }
                pdf_obj* dp = pdf_dict_geta(ctx, obj, PDF_NAME(DecodeParms), PDF_NAME(DP));
                if (dp && !pdf_is_null(ctx, dp)) {
                    if (pdf_is_dict(ctx, dp)) {
                        if (r->filterSt == 1 && r->nFilters == 1) {
                            r->parmsSt = 1;
                            rdParmsDict(ctx, dp, r->parms[0], kParmCap);
                        } else {
                            r->parmsSt = 3;  // a dictionary is only valid for a single filter
                        }
                    } else if (pdf_is_array(ctx, dp)) {
                        const int n = pdf_array_len(ctx, dp);
                        if (r->filterSt != 1 || n != r->nFilters) {
                            r->parmsSt = 3;
                        } else {
                            r->parmsSt = 1;
                            for (int i = 0; i < n; ++i) rdParmsDict(ctx, pdf_array_get(ctx, dp, i), r->parms[i], kParmCap);
                        }
                    } else {
                        r->parmsSt = 2;
                    }
                }

                // ---- colour space
                pdf_obj* cs = pdf_dict_geta(ctx, obj, PDF_NAME(ColorSpace), PDF_NAME(CS));
                r->csSt = rdColorSpace(ctx, cs, 0, r->csName, sizeof r->csName, r->csDetail, sizeof r->csDetail, &r->csComps);

                // ---- decode
                pdf_obj* dec = pdf_dict_geta(ctx, obj, PDF_NAME(Decode), PDF_NAME(D));
                if (dec && !pdf_is_null(ctx, dec)) {
                    if (!pdf_is_array(ctx, dec)) {
                        r->decodeSt = 2;
                    } else {
                        const int n = pdf_array_len(ctx, dec);
                        r->decodeSt = 1;
                        if (n > kMaxDecodeValues) {
                            r->decodeSt = 3;
                        } else {
                            for (int i = 0; i < n; ++i) {
                                pdf_obj* v = pdf_array_get(ctx, dec, i);
                                if (!pdf_is_number(ctx, v)) {
                                    r->decodeSt = 3;
                                    break;
                                }
                                r->decode[i] = static_cast<double>(pdf_to_real(ctx, v));
                                r->nDecode = i + 1;
                            }
                        }
                    }
                }

                // ---- masks: ONE hop; the mask's own masks are never followed
                pdf_obj* sm = pdf_dict_get(ctx, obj, PDF_NAME(SMask));
                pdf_obj* mk = pdf_dict_get(ctx, obj, PDF_NAME(Mask));
                pdf_obj* maskStream = nullptr;
                if (sm && !pdf_is_null(ctx, sm)) {
                    r->maskKind = 1;
                    maskStream = sm;
                } else if (mk && !pdf_is_null(ctx, mk)) {
                    if (pdf_is_array(ctx, mk)) {
                        r->maskKind = 3;
                        r->colorKeyLen = pdf_array_len(ctx, mk);
                        r->maskSt = 1;
                        for (int i = 0; i < r->colorKeyLen && i < 64; ++i)
                            if (!pdf_is_int(ctx, pdf_array_get(ctx, mk, i))) r->maskSt = 4;
                    } else {
                        r->maskKind = 2;
                        maskStream = mk;
                    }
                } else if (r->smaskInData.st == 1 && r->smaskInData.v > 0) {
                    r->maskKind = 4;
                    r->maskSt = 1;
                }
                if (maskStream) {
                    if (!pdf_is_indirect(ctx, maskStream) || !pdf_is_stream(ctx, maskStream) ||
                        !pdf_is_dict(ctx, maskStream)) {
                        r->maskSt = 2;
                    } else {
                        const int mnum = pdf_to_num(ctx, maskStream);
                        r->maskSt = 1;
                        if (mnum == xref) {
                            r->maskSt = 3;
                            copyStr(r->maskNote, sizeof r->maskNote, "the mask is the image itself");
                        } else {
                            rdInt(ctx, maskStream, PDF_NAME(Width), nullptr, &r->mWidth, 1, INT_MAX);
                            rdInt(ctx, maskStream, PDF_NAME(Height), nullptr, &r->mHeight, 1, INT_MAX);
                            rdInt(ctx, maskStream, PDF_NAME(BitsPerComponent), nullptr, &r->mBpc, 1, 16);
                            r->matteSt = pdf_dict_get(ctx, maskStream, PDF_NAME(Matte)) ? 1 : 0;
                            pdf_obj* own[2] = {pdf_dict_get(ctx, maskStream, PDF_NAME(SMask)),
                                               pdf_dict_get(ctx, maskStream, PDF_NAME(Mask))};
                            for (pdf_obj* o2 : own) {
                                if (!o2 || pdf_is_null(ctx, o2)) continue;
                                r->maskHasOwnMask = 1;
                                if (pdf_is_indirect(ctx, o2) && (pdf_to_num(ctx, o2) == xref || pdf_to_num(ctx, o2) == mnum)) {
                                    r->maskSt = 3;
                                    copyStr(r->maskNote, sizeof r->maskNote, "the mask refers back (circular)");
                                }
                            }
                            r->status = 0;
                        }
                    }
                }
            }
        }
    }
    fz_always(ctx) { pdf_drop_obj(ctx, obj); }
    fz_catch(ctx) {
        fz_report_error(ctx);
        r->status = 2;
    }
}

// =============================================================================================
// C++ part: Raw record -> ImageResource (noexcept helpers, no MuPDF)
// =============================================================================================

using Str = std::string;

Meta<int> dimMeta(const RawField& f, const char* what) {
    if (f.st == 1) return Meta<int>::known(static_cast<int>(f.v));
    if (f.st == 0) return Meta<int>::malformed(Str("required /") + what + " is missing");
    if (f.st == 2) return Meta<int>::malformed(Str("/") + what + " is not an integer");
    return Meta<int>::malformed(Str("/") + what + " is out of range (" + std::to_string(f.v) + ")");
}

void applyRaw(const RawImageDict& r, ImageResource* res, MetadataDiagnostics* diag) {
    if (r.status != 0) {
        const char* why = r.status == 1   ? "object number outside the cross-reference table"
                          : r.status == 2 ? "object could not be loaded"
                          : r.status == 3 ? "object is not a stream"
                                          : "object is not an image (/Subtype /Image)";
        auto bad = [&](auto& m) {
            using T = std::decay_t<decltype(m)>;
            m = T::unavailable(MetaReason::ResourceUnresolved, why);
        };
        bad(res->widthPx); bad(res->heightPx); bad(res->bitsPerComponent); bad(res->components);
        bad(res->filterChain); bad(res->filterChainAsWritten); bad(res->filterParms); bad(res->encoding);
        bad(res->encodedBytes); bad(res->mask); bad(res->maskWidthPx); bad(res->maskHeightPx);
        bad(res->maskBitsPerComponent); bad(res->interpolate); bad(res->decodeArray); bad(res->decodeValues);
        bad(res->renderingIntent); bad(res->colorSpaceDetail); bad(res->decodedBytes); bad(res->maskDetail);
        bad(res->matte); bad(res->generation);
        ++diag->dictionaryFailures;
        return;
    }
    if (r.genOk) res->generation = Meta<int>::known(r.gen);

    const bool stencil = r.imageMaskSt == 1 && r.imageMask;
    // ---- filters first: the JPX decision below depends on them
    bool jpx = false;
    std::vector<std::string> written, canonical;
    if (r.filterSt == 1) {
        for (int i = 0; i < r.nFilters; ++i) {
            written.push_back(r.filters[i]);
            canonical.push_back(canonicalFilterName(r.filters[i]));
            if (filterClass(canonical.back()) == FilterClass::Jpx) jpx = true;
        }
    }
    if (r.filterSt == 0) {
        res->filterChain = Meta<std::vector<std::string>>::absent();
        res->filterChainAsWritten = Meta<std::vector<std::string>>::absent();
        res->filterParms = Meta<std::vector<std::string>>::absent();
        res->encoding = Meta<std::string>::known("raw");
    } else if (r.filterSt == 1) {
        res->filterChain = Meta<std::vector<std::string>>::known(canonical);
        res->filterChainAsWritten = Meta<std::vector<std::string>>::known(written);
        res->encoding = encodingOfChain(canonical);
        if (r.parmsSt == 0 || r.parmsSt == 1) {
            std::vector<std::string> parms;
            for (int i = 0; i < r.nFilters; ++i) parms.push_back(r.parmsSt == 1 ? r.parms[i] : "");
            res->filterParms = Meta<std::vector<std::string>>::known(parms);
        } else {
            res->filterParms = Meta<std::vector<std::string>>::malformed(
                r.parmsSt == 2 ? "/DecodeParms is neither a dictionary nor an array"
                               : "/DecodeParms does not match the /Filter chain");
        }
    } else {
        const char* why = r.filterSt == 2 ? "/Filter is neither a name nor an array"
                                          : "/Filter array has a non-name entry or more than 16 entries";
        res->filterChain = Meta<std::vector<std::string>>::malformed(why);  // NOT "uncompressed"
        res->filterChainAsWritten = Meta<std::vector<std::string>>::malformed(why);
        res->filterParms = Meta<std::vector<std::string>>::unavailable(MetaReason::Other, "filter chain is malformed");
        res->encoding = Meta<std::string>::malformed(why);
    }

    // ---- size, components, bits
    res->widthPx = dimMeta(r.width, "Width");
    res->heightPx = dimMeta(r.height, "Height");
    int comps = 0;
    if (stencil) {
        comps = 1;
        res->components = Meta<int>::known(1);
        if (r.bpc.st == 0 || (r.bpc.st == 1 && r.bpc.v == 1)) res->bitsPerComponent = Meta<int>::known(1);
        else res->bitsPerComponent = Meta<int>::malformed("an /ImageMask must have /BitsPerComponent 1");
    } else {
        if (r.csSt == 1) {
            comps = r.csComps;
            res->components = Meta<int>::known(comps);
        } else if (r.csSt == 0 && jpx) {
            res->components = Meta<int>::unsupported("JPXDecode: components come from the codestream, which is not read");
        } else if (r.csSt == 0) {
            res->components = Meta<int>::malformed("no /ColorSpace and not an image mask");
        } else {
            res->components = Meta<int>::malformed("the /ColorSpace is not valid for an image");
        }
        if (r.bpc.st == 1) {
            const bool valid = r.bpc.v == 1 || r.bpc.v == 2 || r.bpc.v == 4 || r.bpc.v == 8 || r.bpc.v == 16;
            res->bitsPerComponent = valid ? Meta<int>::known(static_cast<int>(r.bpc.v))
                                          : Meta<int>::malformed("/BitsPerComponent " + std::to_string(r.bpc.v) +
                                                                 " is not 1, 2, 4, 8 or 16");
        } else if (r.bpc.st == 0 && jpx) {
            res->bitsPerComponent = Meta<int>::unsupported("JPXDecode: bit depth comes from the codestream, which is not read");
        } else if (r.bpc.st == 0) {
            res->bitsPerComponent = Meta<int>::malformed("required /BitsPerComponent is missing");
        } else {
            res->bitsPerComponent = Meta<int>::malformed(r.bpc.st == 2 ? "/BitsPerComponent is not an integer"
                                                                       : "/BitsPerComponent is out of range");
        }
    }
    if (res->widthPx.isKnown() && res->heightPx.isKnown() && res->bitsPerComponent.isKnown() && comps > 0)
        res->decodedBytes = decodedImageBytes(res->widthPx.value(), res->heightPx.value(), res->bitsPerComponent.value(), comps);
    else if (jpx)
        res->decodedBytes = Meta<long long>::unsupported("JPXDecode: size needs the codestream header");
    else
        res->decodedBytes = Meta<long long>::unavailable(MetaReason::Other, "width, height, bits or components not valid");

    // ---- colour space detail (the name/kind stay those of the painted image)
    if (stencil) {
        res->colorSpaceDetail = Meta<std::string>::absent();
    } else if (r.csSt == 1) {
        res->colorSpaceDetail = Meta<std::string>::known(r.csDetail);
    } else if (r.csSt == 0) {
        res->colorSpaceDetail = jpx ? Meta<std::string>::unsupported("JPXDecode: colour space comes from the codestream")
                                    : Meta<std::string>::malformed("no /ColorSpace and not an image mask");
    } else if (r.csSt == 4) {
        res->colorSpaceDetail = Meta<std::string>::malformed(Str("/ColorSpace names the resource /") + r.csName +
                                                             ", which an image XObject cannot resolve");
    } else {
        res->colorSpaceDetail = Meta<std::string>::malformed(r.csSt == 2 ? "/ColorSpace is not a name or an array"
                                                                         : "/ColorSpace is invalid or too deeply nested");
    }

    // ---- colour-space name/kind when no painted image supplied them (describe-only path)
    if (res->colorSpaceName.state() == MetaState::Unavailable && res->colorSpaceName.reason() == MetaReason::NotReadYet) {
        if (stencil) {
            res->colorSpaceName = Meta<std::string>::absent();
            res->colorSpaceKind = Meta<ColorSpaceKind>::absent();
        } else if (r.csSt == 1) {
            const std::string n = r.csName;
            const ColorSpaceKind k = n == "DeviceGray" || n == "CalGray" ? ColorSpaceKind::Gray
                                     : n == "DeviceRGB" || n == "CalRGB" ? ColorSpaceKind::Rgb
                                     : n == "DeviceCMYK"                 ? ColorSpaceKind::Cmyk
                                     : n == "Lab"                        ? ColorSpaceKind::Lab
                                     : n == "Indexed"                    ? ColorSpaceKind::Indexed
                                     : n == "Separation"                 ? ColorSpaceKind::Separation
                                     : n == "DeviceN"                    ? ColorSpaceKind::DeviceN
                                                                         : ColorSpaceKind::Other;
            res->colorSpaceName = Meta<std::string>::known(n);
            res->colorSpaceKind = Meta<ColorSpaceKind>::known(k);
        }
    }

    // ---- stream length (declared, not verified)
    if (r.length.st == 1) res->encodedBytes = Meta<long long>::known(r.length.v);
    else if (r.length.st == 0) res->encodedBytes = Meta<long long>::malformed("/Length is missing");
    else res->encodedBytes = Meta<long long>::malformed("/Length is not a valid non-negative integer");

    // ---- flags
    res->interpolate = r.interpolateSt == 0   ? Meta<bool>::absent()
                       : r.interpolateSt == 1 ? Meta<bool>::known(r.interpolate != 0)
                                              : Meta<bool>::malformed("/Interpolate is not a boolean");
    res->renderingIntent = r.intentSt == 0   ? Meta<std::string>::absent()
                           : r.intentSt == 1 ? Meta<std::string>::known(r.intent)
                                             : Meta<std::string>::malformed("/Intent is not a name");
    if (r.decodeSt == 0) {
        res->decodeArray = Meta<bool>::absent();
        res->decodeValues = Meta<std::vector<double>>::absent();
    } else if (r.decodeSt == 1) {
        const int expect = stencil ? 2 : comps > 0 ? 2 * comps : 0;
        if (expect && r.nDecode != expect) {
            const std::string why = "/Decode has " + std::to_string(r.nDecode) + " numbers, expected " + std::to_string(expect);
            res->decodeArray = Meta<bool>::malformed(why);
            res->decodeValues = Meta<std::vector<double>>::malformed(why);
        } else {
            res->decodeArray = Meta<bool>::known(true);
            res->decodeValues = Meta<std::vector<double>>::known(std::vector<double>(r.decode, r.decode + r.nDecode));
        }
    } else {
        const char* why = r.decodeSt == 2 ? "/Decode is not an array" : "/Decode has non-numeric entries or more than 32 values";
        res->decodeArray = Meta<bool>::malformed(why);
        res->decodeValues = Meta<std::vector<double>>::malformed(why);
    }

    // ---- masks (kept apart from the base image)
    const Meta<int> na = Meta<int>::unavailable(MetaReason::NotApplicable);
    res->maskWidthPx = res->maskHeightPx = res->maskBitsPerComponent = na;
    res->matte = Meta<bool>::unavailable(MetaReason::NotApplicable);
    if (stencil) {
        res->mask = Meta<MaskKind>::known(MaskKind::Stencil);
        res->maskDetail = Meta<std::string>::known("the image itself is an /ImageMask");
    } else if (r.maskKind == 0) {
        res->mask = Meta<MaskKind>::absent();
        res->maskDetail = Meta<std::string>::absent();
    } else if (r.maskSt == 2) {
        res->mask = Meta<MaskKind>::malformed(r.maskKind == 1 ? "/SMask is not an indirect image stream"
                                                              : "/Mask is neither an array nor an indirect image stream");
        res->maskDetail = Meta<std::string>::malformed("invalid mask reference");
    } else if (r.maskSt == 3) {
        res->mask = Meta<MaskKind>::malformed(std::string("circular mask reference: ") + r.maskNote);
        res->maskDetail = Meta<std::string>::known(r.maskNote);
    } else if (r.maskKind == 3) {
        const int expect = comps > 0 ? 2 * comps : 0;
        if (r.maskSt == 4) {
            res->mask = Meta<MaskKind>::malformed("colour-key /Mask has non-integer entries");
        } else if (expect && r.colorKeyLen != expect) {
            res->mask = Meta<MaskKind>::malformed("colour-key /Mask has " + std::to_string(r.colorKeyLen) + " entries, expected " +
                                                  std::to_string(expect));
        } else {
            res->mask = Meta<MaskKind>::known(MaskKind::ColorKey);
        }
        res->maskDetail = Meta<std::string>::known("colour-key array of " + std::to_string(r.colorKeyLen) + " entries");
    } else if (r.maskKind == 4) {
        res->mask = Meta<MaskKind>::known(MaskKind::SoftMaskInData);
        res->maskDetail = Meta<std::string>::known("/SMaskInData " + std::to_string(r.smaskInData.v) + " (alpha inside the JPX data)");
        const Meta<int> inCodestream = Meta<int>::unsupported("alpha is inside the JPX codestream, which is not read");
        res->maskWidthPx = res->maskHeightPx = res->maskBitsPerComponent = inCodestream;
    } else {  // 1 SMask or 2 explicit mask stream
        res->mask = Meta<MaskKind>::known(r.maskKind == 1 ? MaskKind::SoftMask : MaskKind::ExplicitMask);
        res->maskWidthPx = dimMeta(r.mWidth, "Width (of the mask)");
        res->maskHeightPx = dimMeta(r.mHeight, "Height (of the mask)");
        if (r.mBpc.st == 1) res->maskBitsPerComponent = Meta<int>::known(static_cast<int>(r.mBpc.v));
        else if (r.mBpc.st == 0 && r.maskKind == 2) res->maskBitsPerComponent = Meta<int>::known(1);  // an /ImageMask stream
        else res->maskBitsPerComponent = Meta<int>::malformed("mask /BitsPerComponent missing or invalid");
        res->maskDetail = Meta<std::string>::known(r.maskHasOwnMask ? "the mask has its own mask entry (ignored by PDF, not followed)"
                                                                    : "mask dictionary read");
        if (r.maskKind == 1)
            res->matte = r.matteSt ? Meta<bool>::unsupported("/Matte is present; pre-multiplied alpha is not interpreted")
                                   : Meta<bool>::absent();
        ++diag->maskLookups;
    }
}

}  // namespace

void completeResources(fz_context* ctx, fz_document* fzdoc, MetadataCache* cache, std::vector<ImageResource>* resources,
                       MetadataDiagnostics* diag) noexcept {
    if (!resources || !diag) return;
    try {
        pdf_document* doc = ctx && fzdoc ? pdf_specifics(ctx, fzdoc) : nullptr;
        diag->resources = static_cast<int>(resources->size());
        for (ImageResource& res : *resources) {
            if (res.origin != ImageOrigin::XObject || !res.xref) {
                ++diag->inlineResources;
                continue;
            }
            const int xref = *res.xref;
            if (cache) {
                auto it = cache->byXref.find(xref);
                if (it != cache->byXref.end()) {
                    res = it->second;
                    ++cache->hits;
                    ++diag->cacheHits;
                    continue;
                }
            }
            ++diag->cacheMisses;
            RawImageDict raw;  // POD; the only fz_try is inside readDictionary()
            if (doc) {
                readDictionary(ctx, doc, xref, &raw);
            } else {
                std::memset(&raw, 0, sizeof raw);
                raw.status = 2;
            }
            applyRaw(raw, &res, diag);
            if (cache) {
                ++cache->misses;
                cache->byXref[xref] = res;
            }
        }
    } catch (...) {
        // Out of memory while building values: leave the remaining fields as they are (Unavailable: NotReadYet).
        diag->dictionaryFailures += 1;
    }
}

#else  // !PDFFIX_HAVE_MUPDF

void completeResources(fz_context*, fz_document*, MetadataCache*, std::vector<ImageResource>*, MetadataDiagnostics*) noexcept {}

#endif

}  // namespace pdffix::imgmeta
