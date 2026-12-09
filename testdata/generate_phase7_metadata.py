"""Phase 7.3 image resource metadata fixtures: filters, masks, colour spaces, flags and malformed dictionaries.

Stdlib only:  python -I testdata/generate_phase7_metadata.py [--out DIR]   (default DIR = testdata/)
Output is byte-for-byte deterministic (fixed zlib level, no timestamps). Writes

  testdata/phase7_metadata.pdf           one page per case, one painted image object per page
  testdata/phase7_metadata_expected.csv  the DECLARED values each case must produce (written here, by hand,
                                         from the dictionaries this script emits; no application output is read)

Notation of the expected columns (same as core/tests/MetaFormat.h fmt()):
  K:<value>  Known            A  ConfirmedAbsent       U  Unavailable (any reason)
  S          Unsupported      M  Malformed (message is not compared)       empty = not asserted
  vectors: [a|b|c] (strings) or [1 0 1 0] (numbers, %g).
`painted` is 1 when MuPDF must paint the image (a resource exists on the page), 0 when it must not, and ? when
whether MuPDF paints a malformed image is an observation of the dependency, not an assertion.

Only synthetic pixel data is used (gradients and a fixed pseudo-random sequence). The JPEG is the same 8x8
baseline image as testdata/generate_phase7_images.py (made once with Pillow; Pillow is not needed here).
The JPX, CCITT and JBIG2 cases carry placeholder stream bytes: they test the DICTIONARY reader only and are
never claimed as decodable (see docs/prepress/PHASE7_3_NOTES.md, support matrix).
"""
import argparse
import binascii
import csv
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

JPEG8 = bytes.fromhex(
    "ffd8ffe000104a46494600010100000100010000ffdb004300080606070605080707070909080a0c140d0c0b0b0c1912130f141d1a1f1e1d1a1c1c20242e2720222c231c1c2837292c30313434341f27393d38323c2e333432ffdb0043010909090c0b0c180d0d1832211c213232323232323232323232323232323232323232323232323232323232323232323232323232323232323232323232323232ffc00011080008000803011100021101031101ffc4001f0000010501010101010100000000000000000102030405060708090a0bffc400b5100002010303020403050504040000017d01020300041105122131410613516107227114328191a1082342b1c11552d1f02433627282090a161718191a25262728292a3435363738393a434445464748494a535455565758595a636465666768696a737475767778797a838485868788898a92939495969798999aa2a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae1e2e3e4e5e6e7e8e9eaf1f2f3f4f5f6f7f8f9faffc4001f0100030101010101010101010000000000000102030405060708090a0bffc400b51100020102040403040705040400010277000102031104052131061241510761711322328108144291a1b1c109233352f0156272d10a162434e125f11718191a262728292a35363738393a434445464748494a535455565758595a636465666768696a737475767778797a82838485868788898a92939495969798999aa2a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae2e3e4e5e6e7e8e9eaf2f3f4f5f6f7f8f9faffda000c03010002110311003f00a3a1781beefeebf4adf179af98b87f3bdb53ffd9")


class Pdf:
    def __init__(self):
        self.objs = [None]
        self.gens = [0]

    def reserve(self, gen=0):
        self.objs.append(b"")
        self.gens.append(gen)
        return len(self.objs) - 1

    def ref(self, n):
        return f"{n} {self.gens[n]} R"

    def set(self, n, body):
        self.objs[n] = body if isinstance(body, bytes) else body.encode("latin-1")

    def add(self, body, gen=0):
        n = self.reserve(gen)
        self.set(n, body)
        return n

    def stream(self, d, data, length=None, gen=0):
        """d: dictionary entries (no << >>). length: text for /Length, '' to omit it, None = the real length."""
        ln = f" /Length {len(data)}" if length is None else (f" /Length {length}" if length != "" else "")
        return self.add((f"<< {d}{ln} >>\nstream\n").encode("latin-1") + data + b"\nendstream", gen)

    def write(self, path, root):
        out = bytearray(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
        offs = [0]
        for i in range(1, len(self.objs)):
            offs.append(len(out))
            out += f"{i} {self.gens[i]} obj\n".encode() + self.objs[i] + b"\nendobj\n"
        xref = len(out)
        out += f"xref\n0 {len(self.objs)}\n0000000000 65535 f \n".encode()
        for i in range(1, len(self.objs)):
            out += f"{offs[i]:010d} {self.gens[i]:05d} n \n".encode()
        out += f"trailer\n<< /Size {len(self.objs)} /Root {root} 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode()
        Path(path).write_bytes(bytes(out))


def grad(w, h, comps=3):
    out = bytearray()
    for y in range(h):
        for x in range(w):
            px = [(x * 255) // max(w - 1, 1), (y * 255) // max(h - 1, 1), 128, 64]
            out += bytes(px[:comps])
    return bytes(out)


def ahx(data):
    return binascii.hexlify(data).upper() + b">"


def a85(data):
    """Adobe ASCII85, terminated by ~>."""
    import base64
    return base64.a85encode(data) + b"~>"


FIELDS = ["gen", "w", "h", "bpc", "n", "csd", "filt", "asw", "parms", "enc", "len", "dec", "mask", "mw", "mh", "mbpc",
          "matte", "interp", "dca", "dcv", "intent"]
ROWS = []
PAGES = []  # (pagename, xref)


def rgb_ok(w=16, h=16):
    return dict(gen="K:0", w=f"K:{w}", h=f"K:{h}", bpc="K:8", n="K:3", csd="K:DeviceRGB", filt="A", asw="A", parms="A",
                enc="K:raw", dec=f"K:{w * h * 3}", mask="A", interp="A", dca="A", dcv="A", intent="A")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(ROOT / "testdata"))
    out = Path(ap.parse_args().out)
    pdf = Pdf()
    pages_obj = pdf.reserve()
    root = pdf.reserve()
    pdf.set(root, f"<< /Type /Catalog /Pages {pages_obj} 0 R >>")
    page_ids = []

    def case(name, x, exp, painted="?", note="", size=100):
        """x = xref of the image object under test (painted once on its own page)."""
        content = f"q {size} 0 0 {size} 10 10 cm /Im Do Q\n".encode()
        cs = pdf.stream("", content)
        pg = pdf.add(f"<< /Type /Page /Parent {pages_obj} 0 R /MediaBox [0 0 {size + 20} {size + 20}] "
                     f"/Resources << /XObject << /Im {pdf.ref(x)} >> >> /Contents {cs} 0 R >>")
        page_ids.append(pg)
        row = dict(case=name, page=len(page_ids) - 1, xref=x, painted=painted, note=note)
        for f in FIELDS:
            row[f] = exp.get(f, "")
        ROWS.append(row)

    def img(extra, data, w=16, h=16, cs="/DeviceRGB", bpc=8, length=None, gen=0, filt=""):
        d = f"/Type /XObject /Subtype /Image /Width {w} /Height {h}"
        if cs:
            d += f" /ColorSpace {cs}"
        if bpc:
            d += f" /BitsPerComponent {bpc}"
        if filt:
            d += f" /Filter {filt}"
        if extra:
            d += " " + extra
        return pdf.stream(d, data, length=length, gen=gen)

    raw = grad(16, 16)
    fl = zlib.compress(raw, 6)

    # ---------------------------------------------------------------- valid: filters
    x = img("", ahx(a85(fl)), filt="[/AHx /A85 /Fl]")
    e = rgb_ok()
    e.update(filt="K:[ASCIIHexDecode|ASCII85Decode|FlateDecode]", asw="K:[AHx|A85|Fl]", parms="K:[||]",
             len=f"K:{len(ahx(a85(fl)))}")
    case("filters-three-abbreviated", x, e, "1", "three generic filters written with their abbreviations; order preserved")

    x = img("/DecodeParms [null << /Predictor 1 /Colors 3 /Columns 16 >>]", ahx(fl), filt="[/ASCIIHexDecode /FlateDecode]")
    e = rgb_ok()
    e.update(filt="K:[ASCIIHexDecode|FlateDecode]", asw="K:[ASCIIHexDecode|FlateDecode]", parms="K:[|Predictor=1;Colors=3;Columns=16]",
             len=f"K:{len(ahx(fl))}")
    case("filters-parms-array-null-first", x, e, "1", "DecodeParms array with a null entry for the first filter")

    x = img("/DecodeParms << /Predictor 1 /Colors 3 /Columns 16 /BitsPerComponent 8 >>", fl, filt="/FlateDecode")
    e = rgb_ok()
    e.update(filt="K:[FlateDecode]", asw="K:[FlateDecode]", parms="K:[Predictor=1;Colors=3;BitsPerComponent=8;Columns=16]",
             len=f"K:{len(fl)}")
    case("filters-single-with-parms-dict", x, e, "1")

    x = img("", ahx(JPEG8), w=8, h=8, filt="[/AHx /DCT]")
    e = rgb_ok(8, 8)
    e.update(filt="K:[ASCIIHexDecode|DCTDecode]", asw="K:[AHx|DCT]", parms="K:[|]", enc="K:jpeg", len=f"K:{len(ahx(JPEG8))}")
    case("filters-hex-then-dct", x, e, "1", "DCT behind ASCIIHex: codec class jpeg, quality is never inferred", size=60)

    x = img("/Interpolate true /Intent /RelativeColorimetric", JPEG8, w=8, h=8, filt="/DCTDecode")
    e = rgb_ok(8, 8)
    e.update(filt="K:[DCTDecode]", asw="K:[DCTDecode]", parms="K:[]", enc="K:jpeg", len=f"K:{len(JPEG8)}", interp="K:true",
             intent="K:RelativeColorimetric")
    case("dct-interpolate-intent", x, e, "1", size=60)

    # ---------------------------------------------------------------- dictionary-level only formats (placeholder streams)
    x = img("/DecodeParms << /K -1 /Columns 16 /Rows 16 /BlackIs1 true >>", b"\x00\x00\x00\x00", cs="/DeviceGray", bpc=1,
            filt="/CCITTFaxDecode")
    e = dict(gen="K:0", w="K:16", h="K:16", bpc="K:1", n="K:1", csd="K:DeviceGray", filt="K:[CCITTFaxDecode]", asw="K:[CCITTFaxDecode]",
             parms="K:[Columns=16;K=-1;Rows=16;BlackIs1=true]", enc="K:ccitt", len="K:4", dec="K:32", mask="A")
    case("ccitt-dictionary-only", x, e, "?", "placeholder stream: dictionary reader only; CCITT decoding is NOT tested")

    glob = pdf.stream("", b"\x00\x00\x00\x00")
    x = img(f"/DecodeParms << /JBIG2Globals {glob} 0 R >>", b"\x00\x00\x00\x00", cs="/DeviceGray", bpc=1, filt="/JBIG2Decode")
    e = dict(gen="K:0", w="K:16", h="K:16", bpc="K:1", n="K:1", csd="K:DeviceGray", filt="K:[JBIG2Decode]", enc="K:jbig2",
             parms=f"K:[JBIG2Globals=obj {glob}]", len="K:4", dec="K:32", mask="A")
    case("jbig2-dictionary-only", x, e, "?", "placeholder stream: dictionary reader only; JBIG2 decoding is NOT tested")

    x = img("", b"\x00" * 8, cs="", bpc=0, filt="/JPXDecode")
    e = dict(gen="K:0", w="K:16", h="K:16", bpc="S", n="S", csd="S", filt="K:[JPXDecode]", enc="K:jpx", len="K:8", dec="S", mask="A")
    case("jpx-no-colorspace-no-bpc", x, e, "?", "placeholder stream: JPX components/depth live in the codestream and are Unsupported")

    x = img("/SMaskInData 1", b"\x00" * 8, cs="/DeviceRGB", bpc=8, filt="/JPXDecode")
    e = dict(enc="K:jpx", mask="K:SoftMaskInData", mw="S", mh="S", mbpc="S")
    case("jpx-smaskindata", x, e, "?", "alpha inside the JPX data: kind known, size Unsupported")

    # ---------------------------------------------------------------- valid: colour spaces
    icc_stm = pdf.stream("/N 3 /Alternate /DeviceRGB", b"\x00" * 128)
    x = img("", raw, cs=f"[/ICCBased {icc_stm} 0 R]")
    e = rgb_ok()
    e.update(csd="K:ICCBased(N=3, Alternate=DeviceRGB)", len=f"K:{len(raw)}")
    case("cs-iccbased-rgb", x, e, "?", "the profile bytes are a placeholder; only /N and /Alternate are read (and MuPDF falls back to the alternate)")

    icc_g = pdf.stream("/N 1 /Alternate /DeviceGray", b"\x00" * 128)
    x = img("", grad(16, 16, 1), cs=f"[/ICCBased {icc_g} 0 R]")
    case("cs-iccbased-gray", x, dict(gen="K:0", n="K:1", csd="K:ICCBased(N=1, Alternate=DeviceGray)", dec="K:256", mask="A"), "?")

    fn = pdf.stream("/FunctionType 4 /Domain [0 1 0 1] /Range [0 1 0 1 0 1 0 1]", b"{0 0}")
    x = img("", grad(16, 16, 2), cs=f"[/DeviceN [/Cyan /Magenta] /DeviceCMYK {fn} 0 R]")
    case("cs-devicen-2", x, dict(gen="K:0", n="K:2", csd="K:DeviceN(n=2, alt=DeviceCMYK)", dec="K:512", mask="A"), "?")

    x = img("/Decode [1 0]", bytes([0xAA, 0x55] * 32), cs="/DeviceGray", bpc=1)
    case("decode-gray-1bit-inverted", x, dict(gen="K:0", bpc="K:1", n="K:1", csd="K:DeviceGray", dec="K:32", dca="K:true", dcv="K:[1 0]", mask="A"), "1")

    # ---------------------------------------------------------------- valid: masks
    sm = pdf.stream("/Type /XObject /Subtype /Image /Width 4 /Height 4 /ColorSpace /DeviceGray /BitsPerComponent 8 /Matte [0 0 0]", grad(4, 4, 1))
    x = img(f"/SMask {sm} 0 R", raw)
    e = rgb_ok()
    e.update(mask="K:SoftMask", mw="K:4", mh="K:4", mbpc="K:8", matte="S", len=f"K:{len(raw)}")
    case("mask-soft-4x4-with-matte", x, e, "1", "soft mask with its own size; /Matte is present and not interpreted")

    sm2 = pdf.stream("/Type /XObject /Subtype /Image /Width 32 /Height 32 /ColorSpace /DeviceGray /BitsPerComponent 8", grad(32, 32, 1))
    x = img(f"/SMask {sm2} 0 R", raw)
    e = rgb_ok()
    e.update(mask="K:SoftMask", mw="K:32", mh="K:32", mbpc="K:8", matte="A")
    case("mask-soft-larger-than-image", x, e, "1", "mask dimensions are independent of the base image")

    mk = pdf.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ImageMask true /BitsPerComponent 1", bytes([0xAA, 0x55] * 4))
    x = img(f"/Mask {mk} 0 R", raw)
    e = rgb_ok()
    e.update(mask="K:ExplicitMask", mw="K:8", mh="K:8", mbpc="K:1")
    case("mask-explicit", x, e, "1")

    x = img("/Mask [0 10 0 10 0 10]", raw)
    e = rgb_ok()
    e.update(mask="K:ColorKey", mw="U", mh="U", mbpc="U")
    case("mask-colorkey-rgb", x, e, "1")

    x = img("/Mask [0 10]", grad(16, 16, 1), cs="/DeviceGray")
    case("mask-colorkey-gray", x, dict(n="K:1", mask="K:ColorKey"), "1")

    st = pdf.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ImageMask true /BitsPerComponent 1 /Decode [1 0] /Interpolate true", bytes([0xF0, 0x0F] * 4))
    case("stencil-decode-interpolate", st, dict(gen="K:0", w="K:8", h="K:8", bpc="K:1", n="K:1", csd="A", mask="K:Stencil", dca="K:true", dcv="K:[1 0]",
                                                interp="K:true", dec="K:8", filt="A"), "1")

    x = img("", raw, gen=2)
    e = rgb_ok()
    e.update(gen="K:2")
    case("generation-2", x, e, "1", "object written with generation 2 and referenced as 'N 2 R'")

    # ---------------------------------------------------------------- malformed: filters
    x = img("", fl, filt="[/FlateDecode 5]")
    case("bad-filter-non-name-entry", x, dict(filt="M", asw="M", enc="M", parms="U"), "?")
    x = img("", fl, filt="5")
    case("bad-filter-wrong-type", x, dict(filt="M", enc="M"), "?", "a malformed /Filter is never reported as 'no compression'")
    x = img("", b"", filt="[" + " ".join(["/ASCIIHexDecode"] * 17) + "]")
    case("bad-filter-17-entries", x, dict(filt="M", enc="M"), "?", "bounded chain length (16)")
    x = img("", fl, filt="/FooDecode")
    case("filter-unknown-name", x, dict(filt="K:[FooDecode]", enc="S"), "?", "name reported verbatim; codec class Unsupported")
    x = img("", fl, filt="[/Crypt /FlateDecode]")
    case("filter-crypt", x, dict(filt="K:[Crypt|FlateDecode]", enc="S"), "?")
    x = img("/DecodeParms << /Predictor 1 >>", ahx(fl), filt="[/AHx /Fl]")
    case("bad-parms-dict-for-two-filters", x, dict(filt="K:[ASCIIHexDecode|FlateDecode]", parms="M"), "?")
    x = img("/DecodeParms 5", fl, filt="/FlateDecode")
    case("bad-parms-wrong-type", x, dict(filt="K:[FlateDecode]", parms="M"), "?")

    # ---------------------------------------------------------------- malformed: masks (invalid + circular)
    n_self = pdf.reserve()
    pdf.set(n_self, (f"<< /Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 "
                     f"/SMask {n_self} 0 R /Length {len(raw)} >>\nstream\n").encode() + raw + b"\nendstream")
    case("mask-circular-self", n_self, dict(mask="M"), "?", "/SMask refers to the image itself")

    a = pdf.reserve()
    b = pdf.reserve()
    gray = grad(16, 16, 1)
    pdf.set(a, (f"<< /Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 "
                f"/SMask {b} 0 R /Length {len(raw)} >>\nstream\n").encode() + raw + b"\nendstream")
    pdf.set(b, (f"<< /Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceGray /BitsPerComponent 8 "
                f"/SMask {a} 0 R /Length {len(gray)} >>\nstream\n").encode() + gray + b"\nendstream")
    case("mask-circular-pair-a", a, dict(mask="M"), "?", "A /SMask B, B /SMask A: the mask is read one hop, the loop is reported")
    case("mask-circular-pair-b", b, dict(mask="M"), "?")

    x = img("/SMask 5", raw)
    case("bad-mask-smask-not-a-reference", x, dict(mask="M"), "?")
    x = img("/SMask << /Type /XObject /Subtype /Image /Width 4 /Height 4 >>", raw)
    case("bad-mask-smask-direct-dictionary", x, dict(mask="M"), "?")
    x = img("/Mask [0 10]", raw)
    case("bad-mask-colorkey-wrong-length", x, dict(mask="M"), "?", "RGB needs 6 entries")
    x = img("/Mask [0 (a) 0 1 0 1]", raw)
    case("bad-mask-colorkey-non-integer", x, dict(mask="M"), "?")

    # ---------------------------------------------------------------- malformed: sizes, depth, flags
    x = pdf.stream("/Type /XObject /Subtype /Image /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8", raw)
    case("bad-width-missing", x, dict(w="M", dec="U"), "?")
    x = pdf.stream("/Type /XObject /Subtype /Image /Width -4 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8", raw)
    case("bad-width-negative", x, dict(w="M", dec="U"), "?")
    x = pdf.stream("/Type /XObject /Subtype /Image /Width 16.5 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8", raw)
    case("bad-width-real", x, dict(w="M"), "?")
    x = pdf.stream("/Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB", raw)
    case("bad-bpc-missing", x, dict(bpc="M", dec="U"), "?")
    x = pdf.stream("/Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent (8)", raw)
    case("bad-bpc-wrong-type", x, dict(bpc="M"), "?")
    x = img("", raw, bpc=7)
    case("bad-bpc-7", x, dict(bpc="M", dec="U"), "?")
    x = pdf.stream("/Type /XObject /Subtype /Image /Width 16 /Height 16 /BitsPerComponent 8", raw)
    case("bad-no-colorspace", x, dict(n="M", csd="M", dec="U"), "?")
    x = img("", raw, cs="/Cs0")
    case("bad-colorspace-unresolved-name", x, dict(n="M", csd="M"), "?", "an image XObject cannot name a resource colour space")
    x = img("", raw, cs="/Pattern")
    case("bad-colorspace-pattern", x, dict(n="M", csd="M"), "?")
    icc_nn = pdf.stream("/Alternate /DeviceRGB", b"\x00" * 16)
    x = img("", raw, cs=f"[/ICCBased {icc_nn} 0 R]")
    case("bad-colorspace-icc-without-N", x, dict(n="M", csd="M"), "?")
    icc_n2 = pdf.stream("/N 2", b"\x00" * 16)
    x = img("", raw, cs=f"[/ICCBased {icc_n2} 0 R]")
    case("bad-colorspace-icc-N-2", x, dict(n="M", csd="M"), "?")
    x = img("", bytes([0] * 256), cs="[/Indexed /DeviceRGB 300 <00>]", w=16, h=16)
    case("bad-colorspace-indexed-hival-300", x, dict(n="M", csd="M"), "?")

    ci = pdf.reserve()
    pdf.set(ci, f"[/Indexed {ci} 0 R 3 <00010203>]")
    x = img("", bytes([0] * 256), cs=f"{ci} 0 R", w=16, h=16)
    case("cycle-colorspace-indexed-base-is-itself", x, dict(n="M", csd="M"), "?", "recursion bounded at depth 4")

    ic = pdf.reserve()
    pdf.set(ic, (f"<< /N 3 /Alternate [/ICCBased {ic} 0 R] /Length 4 >>\nstream\n").encode() + b"\x00\x00\x00\x00" + b"\nendstream")
    x = img("", raw, cs=f"[/ICCBased {ic} 0 R]")
    case("cycle-icc-alternate-is-itself", x, dict(n="K:3", csd="K:ICCBased(N=3, Alternate=ICCBased(N=3, Alternate=ICCBased(N=3, Alternate=ICCBased(N=3, Alternate=ICCBased(N=3, Alternate=invalid)))))"), "?", "the alternate loop is followed to the depth bound (4 further levels) and then cut; N stays known")

    x = pdf.add((f"<< /Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Length (abc) >>\nstream\n").encode() + raw + b"\nendstream")
    case("bad-length-wrong-type", x, dict(len="M"), "?")
    x = pdf.add((f"<< /Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Length -5 >>\nstream\n").encode() + raw + b"\nendstream")
    case("bad-length-negative", x, dict(len="M"), "?")
    x = img("/Decode [0 1]", raw)
    case("bad-decode-wrong-length", x, dict(dca="M", dcv="M"), "?")
    x = img("/Decode [0 1 0 (x) 0 1]", raw)
    case("bad-decode-non-numeric", x, dict(dca="M", dcv="M"), "?")
    x = img("/Decode [" + " ".join(["0", "1"] * 17) + "]", raw)
    case("bad-decode-34-numbers", x, dict(dca="M", dcv="M"), "?", "bounded at 32 values")
    x = img("/Interpolate 1", raw)
    case("bad-interpolate-wrong-type", x, dict(interp="M"), "?")
    x = img("/Intent 5", raw)
    case("bad-intent-wrong-type", x, dict(intent="M"), "?")
    x = img("", raw, cs="/DeviceRGB", bpc=8, w=2147483647, h=2147483647)
    case("size-overflow-int32max-squared", x, dict(w="K:2147483647", h="K:2147483647", dec="M"), "?", "product overflows 63 bits: Malformed, never computed in wrap-around")
    x = img("", grad(4, 4, 1), cs="/DeviceGray", bpc=8, w=100000, h=100000)
    case("size-declared-10-gigabytes", x, dict(w="K:100000", h="K:100000", n="K:1", dec="K:10000000000", len="K:16"), "?",
         "huge declared size with 16 bytes of data: read as numbers only, nothing is allocated")
    x = pdf.add((f"<< /Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Length 9223372036854775807 >>\nstream\n").encode() + raw + b"\nendstream")
    case("length-int64-max", x, dict(len="K:9223372036854775807"), "?", "declared, not verified")

    # ---------------------------------------------------------------- objects that are not image streams
    form = pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 10 10]", b"0 0 5 5 re f\n")
    dct = pdf.add("<< /Type /XObject /Subtype /Image /Width 4 /Height 4 >>")  # dictionary, no stream
    meta = []
    for nm, xr in (("not-an-image-form", form), ("not-a-stream-dictionary", dct)):
        meta.append((nm, xr))
    # kept out of the page list: describe-only rows (painted = n/a)
    for nm, xr in meta:
        ROWS.append(dict(case=nm, page=-1, xref=xr, painted="n/a", note="describe-only: not an image stream", **{f: "U" for f in FIELDS}))

    # ---------------------------------------------------------------- finish
    kids = " ".join(f"{p} 0 R" for p in page_ids)
    pdf.set(pages_obj, f"<< /Type /Pages /Kids [{kids}] /Count {len(page_ids)} >>")
    out.mkdir(parents=True, exist_ok=True)
    pdf.write(out / "phase7_metadata.pdf", root)
    with open(out / "phase7_metadata_expected.csv", "w", newline="\n") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["case", "page", "xref", "painted"] + FIELDS + ["note"])
        for r in ROWS:
            w.writerow([r["case"], r["page"], r["xref"], r["painted"]] + [r[k] for k in FIELDS] + [r["note"]])
    print(f"wrote {len(page_ids)} pages, {len(ROWS)} expectation rows to {out}")


if __name__ == "__main__":
    main()
