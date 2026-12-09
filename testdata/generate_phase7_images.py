"""Phase 7 image-inspection regression fixtures: image identity, placement geometry, masks, filters.

Introduced by the Phase 7.0 spike, promoted to permanent regression data in Phase 7.1.
Stdlib only: `python -I testdata/generate_phase7_images.py [--out DIR]` (default DIR = testdata/).
Output is byte-for-byte deterministic. The committed outputs are listed with their SHA-256 in
testdata/phase7_fixtures.sha256, which image_inspection_test verifies.
Writes, deterministically:

  testdata/phase7_images.pdf           one page per case (see build_main below)
  testdata/phase7_images_expected.csv  analytically computed expectations (no app output is read)
  testdata/phase7_perf_images.pdf      synthetic image-heavy document for timing only

Expected PPI values are computed here with `decimal` (60 digits) from the PDF-space matrix, the
image pixel size and the page /UserUnit, via the singular values of the pixel->page Jacobian.
The only embedded binary is an 8x8 baseline JPEG (hex literal below) made once with Pillow
(quality 75, 4:4:4); Pillow is NOT needed to run this script.

Rows with callbacks == "?" are observational: MuPDF decides whether such a paint reaches the
device (degenerate matrices, soft-mask definitions, Type 3 glyphs, ...).
"""
import base64
import csv
import zlib
from decimal import Decimal, getcontext
from pathlib import Path

getcontext().prec = 60
ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "testdata"
OUT_PDF = OUT_DIR / "phase7_images.pdf"
OUT_CSV = OUT_DIR / "phase7_images_expected.csv"
OUT_PERF = OUT_DIR / "phase7_perf_images.pdf"  # git-ignored, timing only

JPEG8 = bytes.fromhex(
    "ffd8ffe000104a46494600010100000100010000ffdb004300080606070605080707070909080a0c140d0c0b0b0c1912130f141d1a1f1e1d1a1c1c20242e2720222c231c1c2837292c30313434341f27393d38323c2e333432ffdb0043010909090c0b0c180d0d1832211c213232323232323232323232323232323232323232323232323232323232323232323232323232323232323232323232323232ffc00011080008000803011100021101031101ffc4001f0000010501010101010100000000000000000102030405060708090a0bffc400b5100002010303020403050504040000017d01020300041105122131410613516107227114328191a1082342b1c11552d1f02433627282090a161718191a25262728292a3435363738393a434445464748494a535455565758595a636465666768696a737475767778797a838485868788898a92939495969798999aa2a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae1e2e3e4e5e6e7e8e9eaf1f2f3f4f5f6f7f8f9faffc4001f0100030101010101010101010000000000000102030405060708090a0bffc400b51100020102040403040705040400010277000102031104052131061241510761711322328108144291a1b1c109233352f0156272d10a162434e125f11718191a262728292a35363738393a434445464748494a535455565758595a636465666768696a737475767778797a82838485868788898a92939495969798999aa2a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae2e3e4e5e6e7e8e9eaf2f3f4f5f6f7f8f9faffda000c03010002110311003f00a3a1781beefeebf4adf179af98b87f3bdb53ffd9")


# ---------------------------------------------------------------- PDF writer
class Pdf:
    def __init__(self):
        self.objs = [None]  # 1-based

    def reserve(self):
        self.objs.append(b"")
        return len(self.objs) - 1

    def set(self, n, body):
        self.objs[n] = body if isinstance(body, bytes) else body.encode("latin-1")

    def add(self, body):
        n = self.reserve()
        self.set(n, body)
        return n

    def stream(self, d, data, n=None):
        """d: dictionary entries without << >> and without /Length."""
        body = (f"<< {d} /Length {len(data)} >>\nstream\n").encode("latin-1") + data + b"\nendstream"
        if n is None:
            return self.add(body)
        self.set(n, body)
        return n

    def write(self, path, root):
        out = bytearray(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
        offs = [0]
        for i in range(1, len(self.objs)):
            offs.append(len(out))
            out += f"{i} 0 obj\n".encode() + self.objs[i] + b"\nendobj\n"
        xref = len(out)
        out += f"xref\n0 {len(self.objs)}\n0000000000 65535 f \n".encode()
        for i in range(1, len(self.objs)):
            out += f"{offs[i]:010d} 00000 n \n".encode()
        out += f"trailer\n<< /Size {len(self.objs)} /Root {root} 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode()
        Path(path).write_bytes(bytes(out))


def fmt(v):
    s = format(v, ".12f").rstrip("0").rstrip(".")
    return s if s not in ("", "-0") else "0"


# ---------------------------------------------------------------- pixel data
def grad(w, h, comps=3):
    out = bytearray()
    for y in range(h):
        for x in range(w):
            px = [(x * 255) // max(w - 1, 1), (y * 255) // max(h - 1, 1), 128, 64]
            out += bytes(px[:comps])
    return bytes(out)


MARKER = bytes([255, 0, 0,  0, 255, 0,   # TL red, TR green
                0, 0, 255,  255, 255, 0])  # BL blue, BR yellow


def rl_encode(data):
    out = bytearray()
    for i in range(0, len(data), 128):
        chunk = data[i:i + 128]
        out.append(len(chunk) - 1)
        out += chunk
    out.append(128)
    return bytes(out)


# ---------------------------------------------------------------- reference geometry (Decimal)
def ref_ppi(m, w, h, userunit=1):
    """m = (a,b,c,d) of the PDF-space matrix. Returns dict of reference values."""
    a, b, c, d = (Decimal(repr(float(v))) for v in m[:4])
    W, H, uu = Decimal(w), Decimal(h), Decimal(repr(float(userunit)))
    p, r, q, s = a / W, b / W, c / H, d / H  # J = [[p q],[r s]] user units / pixel
    ppiU = Decimal(72) / (uu * (a * a + b * b).sqrt() / W) if (a or b) else None
    ppiV = Decimal(72) / (uu * (c * c + d * d).sqrt() / H) if (c or d) else None
    tr = p * p + q * q + r * r + s * s
    det = p * s - q * r
    disc = tr * tr - 4 * det * det
    disc = disc if disc > 0 else Decimal(0)
    s1 = ((tr + disc.sqrt()) / 2).sqrt()
    s2 = ((tr - disc.sqrt()) / 2).sqrt() if tr - disc.sqrt() > 0 else Decimal(0)
    # tr - sqrt(disc) cancels; recompute sigma2 from sigma1 and |det| with full precision
    s2 = abs(det) / s1 if s1 > 0 else Decimal(0)
    ppiMin = Decimal(72) / (uu * s1) if s1 > 0 else None
    ppiMax = Decimal(72) / (uu * s2) if s2 > 0 else None
    return {"ppiU": ppiU, "ppiV": ppiV, "ppiMin": ppiMin, "ppiMax": ppiMax,
            "det": float(a * d - b * c)}


def g(v):
    return "" if v is None else format(v, ".12g")


# ---------------------------------------------------------------- expectation table
ROWS = []  # filled by Page.place / Page.inline


class Page:
    def __init__(self, pdf, idx, case, w=200, h=200, extra="", userunit=1):
        self.pdf, self.idx, self.case = pdf, idx, case
        self.w, self.h, self.extra, self.userunit = w, h, extra, userunit
        self.ops = []
        self.xobj = {}   # name -> obj num
        self.props = {}  # name -> obj num (optional content)
        self.pat = {}
        self.fonts = {}
        self.gs = {}
        self.annots = []
        self.ord = 0
        self.inline_k = 0

    def expect(self, sub, key, origin, filters, mask, w, h, m, cb, marker=0, note="",
               cs=""):
        ref = ref_ppi(m, w, h, self.userunit)
        o = -1
        if cb == "1":
            o = self.ord
            self.ord += 1
        ROWS.append(dict(page=self.idx, case=self.case, sub=sub, ordinal=o, key=key, origin=origin,
                         filters=filters, mask=mask, w=w, h=h, a=m[0], b=m[1], c=m[2], d=m[3],
                         e=m[4], f=m[5], ppiU=g(ref["ppiU"]), ppiV=g(ref["ppiV"]),
                         ppiMin=g(ref["ppiMin"]), ppiMax=g(ref["ppiMax"]), det=ref["det"],
                         userunit=self.userunit, callbacks=cb, marker=marker, cs=cs, note=note))

    def do(self, name, m):
        self.ops.append(f"q {' '.join(fmt(v) for v in m)} cm /{name} Do Q")

    def place(self, sub, name, xref, m, w, h, filters="", mask="None", cb="1", marker=0, note="",
              cs="", fill=""):
        self.ops.append(f"q {fill} {' '.join(fmt(v) for v in m)} cm /{name} Do Q")
        self.expect(sub, f"x{xref}", "XObject", filters, mask, w, h, m, cb, marker, note, cs)

    def build(self):
        res = []
        if self.xobj:
            res.append("/XObject << " + " ".join(f"/{k} {v} 0 R" for k, v in self.xobj.items()) + " >>")
        if self.pat:
            res.append("/Pattern << " + " ".join(f"/{k} {v} 0 R" for k, v in self.pat.items()) + " >>")
        if self.props:
            res.append("/Properties << " + " ".join(f"/{k} {v} 0 R" for k, v in self.props.items()) + " >>")
        if self.fonts:
            res.append("/Font << " + " ".join(f"/{k} {v} 0 R" for k, v in self.fonts.items()) + " >>")
        if self.gs:
            res.append("/ExtGState << " + " ".join(f"/{k} {v} 0 R" for k, v in self.gs.items()) + " >>")
        body = b"\n".join(o if isinstance(o, bytes) else o.encode("latin-1") for o in self.ops) + b"\n"
        content = self.pdf.stream("", body)
        annots = (" /Annots [" + " ".join(f"{a} 0 R" for a in self.annots) + "]") if self.annots else ""
        uu = f" /UserUnit {self.userunit}" if self.userunit != 1 else ""
        self.pdf.set(self.obj, f"<< /Type /Page /Parent 2 0 R /Contents {content} 0 R "
                     f"/Resources << {' '.join(res)} >>{annots}{uu} {self.extra} >>")
        return self.obj


def mul(m, c):
    """m x c, PDF row-vector convention (m applied first)."""
    return (m[0] * c[0] + m[1] * c[2], m[0] * c[1] + m[1] * c[3],
            m[2] * c[0] + m[3] * c[2], m[2] * c[1] + m[3] * c[3],
            m[4] * c[0] + m[5] * c[2] + c[4], m[4] * c[1] + m[5] * c[3] + c[5])


def image(pdf, w, h, data, cs="/DeviceRGB", bpc=8, filt="", extra="", dp=""):
    d = f"/Type /XObject /Subtype /Image /Width {w} /Height {h} /ColorSpace {cs} /BitsPerComponent {bpc} {extra}"
    if filt:
        d += f" /Filter {filt}"
    if dp:
        d += f" /DecodeParms {dp}"
    return pdf.stream(d, data)


def flate(data):
    return zlib.compress(data, 9)


def build_main():
    pdf = Pdf()
    cat, pages = pdf.reserve(), pdf.reserve()
    P = []

    def new_page(case, **kw):
        pg = Page(pdf, len(P), case, **kw)
        pg.obj = pdf.reserve()
        P.append(pg)
        return pg

    # Shared across pages: reuse test
    S = image(pdf, 20, 20, flate(grad(20, 20)), filt="/FlateDecode")
    A = image(pdf, 300, 300, flate(grad(300, 300)), filt="/FlateDecode")
    M = image(pdf, 2, 2, MARKER)

    # 0 basic ----------------------------------------------------------
    pg = new_page("basic")
    gray = image(pdf, 100, 100, grad(100, 100, 1), cs="/DeviceGray")
    cmyk = image(pdf, 50, 50, grad(50, 50, 4), cs="/DeviceCMYK")
    pg.xobj.update(A=A, G=gray, K=cmyk, S=S)
    pg.place("a-upright", "A", A, (72, 0, 0, 72, 10, 10), 300, 300, "FlateDecode", cs="DeviceRGB")
    pg.place("a-reused-bigger", "A", A, (144, 0, 0, 144, 10, 90), 300, 300, "FlateDecode", cs="DeviceRGB")
    pg.place("gray", "G", gray, (50, 0, 0, 50, 100, 10), 100, 100, "", cs="DeviceGray")
    pg.place("cmyk", "K", cmyk, (36, 0, 0, 36, 100, 70), 50, 50, "", cs="DeviceCMYK")
    pg.place("shared-with-pages-17-18", "S", S, (20, 0, 0, 20, 160, 160), 20, 20, "FlateDecode", cs="DeviceRGB")

    # 1 markers_ctm: orientation / mirroring validated by rendering ------------
    pg = new_page("markers_ctm", w=400, h=400)
    pg.xobj.update(M=M)
    import math
    def rot(deg, sx, sy, e, f):
        t = math.radians(deg)
        return (sx * math.cos(t), sx * math.sin(t), -sy * math.sin(t), sy * math.cos(t), e, f)
    mats = [
        ("upright", (60, 0, 0, 60, 20, 320)),
        ("rot90", rot(90, 60, 60, 160, 320)),
        ("rot30", rot(30, 60, 60, 190, 320)),
        ("mirror-x", (-60, 0, 0, 60, 380, 320)),
        ("mirror-y", (60, 0, 0, -60, 20, 260)),
        ("rot-mirror", rot(45, -60, 60, 200, 190)),
        ("shear", (60, 0, 25, 60, 20, 100)),
        ("nonuniform", (120, 0, 0, 30, 130, 100)),
        ("combined", (50 * math.cos(0.5) + 10, 50 * math.sin(0.5), -20 * math.sin(0.5) + 15, 20 * math.cos(0.5), 290, 40)),
    ]
    for sub, m in mats:
        pg.place(sub, "M", M, tuple(round(v, 6) for v in m), 2, 2, "", marker=1, cs="DeviceRGB")

    # 2 singular -------------------------------------------------------
    pg = new_page("singular")
    pg.xobj.update(A=A)
    pg.place("near-singular-1e-7", "A", A, (100, 0, 0, 0.0000001, 10, 150), 300, 300, "FlateDecode", cb="?", cs="DeviceRGB")
    pg.place("near-singular-1e-3", "A", A, (100, 0, 0, 0.001, 10, 140), 300, 300, "FlateDecode", cb="?", cs="DeviceRGB")
    pg.place("collapsed-parallel", "A", A, (100, 0, 50, 0, 10, 120), 300, 300, "FlateDecode", cb="?", cs="DeviceRGB")
    pg.place("collapsed-diagonal", "A", A, (100, 100, 50, 50, 10, 20), 300, 300, "FlateDecode", cb="?", cs="DeviceRGB")
    pg.place("zero-matrix", "A", A, (0, 0, 0, 0, 10, 100), 300, 300, "FlateDecode", cb="?", cs="DeviceRGB")
    pg.place("one-column-zero", "A", A, (80, 0, 0, 0, 10, 90), 300, 300, "FlateDecode", cb="?", cs="DeviceRGB")

    # 3 inline ---------------------------------------------------------
    pg = new_page("inline")
    inl1 = grad(4, 4)
    inl2 = bytes(reversed(grad(4, 4)))
    form_inline = pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 100 100]",
                             b"q 40 0 0 40 5 5 cm\nBI /W 4 /H 4 /BPC 8 /CS /RGB ID " + inl1 + b"\nEI Q\n")
    def inline(pg, container, k, data, m, sub, cs="DeviceRGB"):
        pg.ops.append((f"q {' '.join(fmt(v) for v in m)} cm\nBI /W 4 /H 4 /BPC 8 /CS /RGB ID ").encode()
                      + data + b"\nEI Q")
        pg.expect(sub, f"i:{container}:{k}", "Inline", "", "None", 4, 4, m, "1", cs=cs)
    pg.xobj.update(F=form_inline, S=S)
    inline(pg, "p3", 0, inl1, (30, 0, 0, 30, 10, 160), "inline-a")
    inline(pg, "p3", 1, inl2, (30, 0, 0, 30, 50, 160), "inline-b")
    for k in range(3):
        m_form = (1, 0, 0, 1, 10 + 60 * k, 100)
        pg.ops.append(f"q {' '.join(fmt(v) for v in m_form)} cm /F Do Q")
        pg.expect(f"form-inline-{k}", f"i:f{form_inline}:0", "Inline", "", "None", 4, 4,
                  (40, 0, 0, 40, 10 + 60 * k + 5, 105), "1", cs="DeviceRGB",
                  note="same inline image inside a reusable form: one resource, 3 placements")

    # 4 scoped names ---------------------------------------------------
    pg = new_page("scoped_names")
    imA = image(pdf, 10, 10, grad(10, 10))
    imB = image(pdf, 10, 10, grad(10, 10)[::-1])
    form_own = pdf.stream(f"/Type /XObject /Subtype /Form /BBox [0 0 100 100] /Resources << /XObject << /Im1 {imB} 0 R >> >>",
                          b"q 40 0 0 40 0 0 cm /Im1 Do Q\n")
    form_inh = pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 100 100]",
                          b"q 40 0 0 40 0 0 cm /Im1 Do Q\n")  # no /Resources: inherits the page's
    pg.xobj.update(Im1=imA, FO=form_own, FI=form_inh)
    pg.place("page-Im1", "Im1", imA, (40, 0, 0, 40, 10, 150), 10, 10)
    pg.ops.append("q 1 0 0 1 60 150 cm /FO Do Q")
    pg.expect("form-own-Im1", f"x{imB}", "XObject", "", "None", 10, 10, (40, 0, 0, 40, 60, 150), "1",
              cs="DeviceRGB", note="same name /Im1, different XObject, resolved in the form's own resources")
    pg.ops.append("q 1 0 0 1 110 150 cm /FI Do Q")
    pg.expect("form-inherits-Im1", f"x{imA}", "XObject", "", "None", 10, 10, (40, 0, 0, 40, 110, 150), "1",
              cs="DeviceRGB", note="form without /Resources: name resolves in the page's resources")

    # 5 identical pixels / two names ------------------------------------
    pg = new_page("identical_pixels")
    data = grad(16, 16)
    X1 = image(pdf, 16, 16, data)
    X2 = image(pdf, 16, 16, data)
    pg.xobj.update(ImA=X1, ImB=X1, ImC=X2)
    pg.place("X1-under-ImA", "ImA", X1, (40, 0, 0, 40, 10, 150), 16, 16)
    pg.place("X1-under-ImB", "ImB", X1, (40, 0, 0, 40, 60, 150), 16, 16, note="same XObject, other name: same resource")
    pg.place("X2-identical-bytes", "ImC", X2, (40, 0, 0, 40, 110, 150), 16, 16, note="distinct XObject, identical pixels: distinct resource")

    # 6 filters ---------------------------------------------------------
    pg = new_page("filters", w=300, h=200)
    d8 = grad(16, 16)
    f_raw = image(pdf, 16, 16, d8)
    f_fl = image(pdf, 16, 16, flate(d8), filt="/FlateDecode")
    f_ahx = image(pdf, 16, 16, (flate(d8).hex() + ">").encode(), filt="[/ASCIIHexDecode /FlateDecode]")
    f_a85 = image(pdf, 16, 16, base64.a85encode(flate(d8)) + b"~>", filt="[/ASCII85Decode /FlateDecode]")
    f_rl = image(pdf, 16, 16, rl_encode(d8), filt="/RunLengthDecode")
    f_dct = image(pdf, 8, 8, JPEG8, filt="/DCTDecode")
    rows = b"".join(b"\x00" + d8[y * 48:(y + 1) * 48] for y in range(16))
    f_pred = image(pdf, 16, 16, flate(rows), filt="/FlateDecode", dp="<< /Predictor 15 /Colors 3 /Columns 16 >>")
    items = [("raw", f_raw, "", 16), ("flate", f_fl, "FlateDecode", 16),
             ("ahx+flate", f_ahx, "ASCIIHexDecode|FlateDecode", 16),
             ("a85+flate", f_a85, "ASCII85Decode|FlateDecode", 16), ("runlength", f_rl, "RunLengthDecode", 16),
             ("dct", f_dct, "DCTDecode", 8), ("flate-predictor", f_pred, "FlateDecode", 16)]
    for i, (sub, x, flt, sz) in enumerate(items):
        pg.xobj[f"F{i}"] = x
        pg.place(sub, f"F{i}", x, (30, 0, 0, 30, 10 + 40 * i, 150), sz, sz, flt, cs="DeviceRGB")

    # 7 masks + colour spaces --------------------------------------------
    pg = new_page("masks_cs", w=400, h=300)
    sm = image(pdf, 8, 8, grad(8, 8, 1), cs="/DeviceGray")
    base_sm = image(pdf, 16, 16, grad(16, 16), extra=f"/SMask {sm} 0 R")
    mstream = pdf.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ImageMask true /BitsPerComponent 1",
                         bytes([0xAA, 0x55] * 4))
    base_mk = image(pdf, 16, 16, grad(16, 16), extra=f"/Mask {mstream} 0 R")
    base_ck = image(pdf, 16, 16, grad(16, 16), extra="/Mask [0 20 0 20 100 140]")
    stencil = pdf.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ImageMask true /BitsPerComponent 1",
                         bytes([0xF0, 0x0F] * 4))
    stencil_dec = pdf.stream("/Type /XObject /Subtype /Image /Width 8 /Height 8 /ImageMask true /BitsPerComponent 1 /Decode [1 0] /Interpolate true",
                             bytes([0xF0, 0x0F] * 4))
    intent = image(pdf, 16, 16, grad(16, 16), extra="/Intent /Perceptual /Interpolate true /Decode [1 0 1 0 1 0]")
    b16 = image(pdf, 4, 4, bytes(range(96)), bpc=16)
    bit1 = image(pdf, 16, 16, bytes([0xAA, 0x55] * 16), cs="/DeviceGray", bpc=1)
    idx = image(pdf, 4, 4, bytes([i % 4 for i in range(16)]), cs="[/Indexed /DeviceRGB 3 <FF0000 00FF00 0000FF FFFF00>]")
    lab = image(pdf, 4, 4, grad(4, 4), cs="[/Lab << /WhitePoint [0.9505 1 1.089] /Range [-128 127 -128 127] >>]")
    sep = image(pdf, 4, 4, grad(4, 4, 1), cs="[/Separation /SpotX /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >>]")
    names = [("smask", base_sm, "SoftMask", ""), ("explicit-mask", base_mk, "ExplicitMask", ""),
             ("colorkey", base_ck, "ColorKey", ""), ("stencil", stencil, "Stencil", ""),
             ("stencil-decode-interp", stencil_dec, "Stencil", ""), ("intent-decode-interp", intent, "None", ""),
             ("16bpc", b16, "None", ""), ("1bit-gray", bit1, "None", ""), ("indexed", idx, "None", ""),
             ("lab", lab, "None", ""), ("separation", sep, "None", "")]
    for i, (sub, x, mk, flt) in enumerate(names):
        nm = f"X{i}"
        pg.xobj[nm] = x
        sizes = {"smask": 16, "explicit-mask": 16, "colorkey": 16, "stencil": 8, "stencil-decode-interp": 8,
                 "intent-decode-interp": 16, "16bpc": 4, "1bit-gray": 16, "indexed": 4, "lab": 4, "separation": 4}
        sz = sizes[sub]
        col = (i % 6) * 60 + 10
        row = 230 - (i // 6) * 60
        fill = "0 0 0 rg" if mk == "Stencil" else ""
        pg.place(sub, nm, x, (40, 0, 0, 40, col, row), sz, sz, flt, mask=mk, fill=fill)
    pat_tiles = pdf.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 10 10] /XStep 10 /YStep 10 /Resources << >>",
                           b"1 0 0 rg 0 0 5 5 re f\n")
    pg.pat["Pt1"] = pat_tiles
    pg.ops.append("/Pattern cs /Pt1 scn")
    pg.place("stencil-with-pattern-fill", "X3", stencil, (40, 0, 0, 40, 10, 10), 8, 8, mask="Stencil", cb="?",
             note="stencil + pattern colour: MuPDF uses clip_image_mask, not fill_image_mask")

    # 8 nested forms ------------------------------------------------------
    pg = new_page("nested_forms", w=300, h=300)
    leaf = image(pdf, 10, 10, grad(10, 10))
    f2 = pdf.stream(f"/Type /XObject /Subtype /Form /BBox [0 0 100 100] /Matrix [0.866 0.5 -0.5 0.866 0 0] /Resources << /XObject << /Im {leaf} 0 R >> >>",
                    b"q 20 0 0 20 0 0 cm /Im Do Q\n")
    f1 = pdf.stream(f"/Type /XObject /Subtype /Form /BBox [0 0 200 200] /Matrix [2 0 0 2 0 0] /Resources << /XObject << /F2 {f2} 0 R >> >>",
                    b"q 1 0 0 1 10 10 cm /F2 Do Q\nq 1 0 0 1 40 10 cm /F2 Do Q\n")
    pg.xobj.update(F1=f1)
    F2M = (0.866, 0.5, -0.5, 0.866, 0, 0)
    def leaf_matrix(page_t, f2_t):
        c = (1, 0, 0, 1, page_t[0], page_t[1])            # page: q T cm /F1 Do
        c = mul((2, 0, 0, 2, 0, 0), c)                    # F1 /Matrix
        c = mul((1, 0, 0, 1, f2_t[0], f2_t[1]), c)        # F1 content: q T cm /F2 Do
        c = mul(F2M, c)                                   # F2 /Matrix
        return mul((20, 0, 0, 20, 0, 0), c)               # F2 content: q 20 0 0 20 0 0 cm /Im Do
    for pt, tag in (((10, 10), "first"), ((120, 10), "again")):
        pg.ops.append(f"q 1 0 0 1 {pt[0]} {pt[1]} cm /F1 Do Q")
        for ft, which in (((10, 10), "f2-a"), ((40, 10), "f2-b")):
            pg.expect(f"f1-{tag}-{which}", f"x{leaf}", "XObject", "", "None", 10, 10, leaf_matrix(pt, ft), "1",
                      cs="DeviceRGB", note="nested forms; leaf matrix composed independently in the generator")

    # 9 tiling pattern with an image -----------------------------------------
    pg = new_page("pattern")
    pim = image(pdf, 10, 10, grad(10, 10))
    ptile = pdf.stream(f"/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 20 20] /XStep 20 /YStep 20 /Resources << /XObject << /PI {pim} 0 R >> >>",
                       b"q 10 0 0 10 2 2 cm /PI Do Q\nq 5 0 0 5 12 12 cm\nBI /W 2 /H 2 /BPC 8 /CS /RGB ID " + MARKER + b"\nEI Q\n")
    pg.pat["P1"] = ptile
    pg.ops.append("/Pattern cs /P1 scn 20 20 60 40 re f")  # 3x2 tiles
    ROWS.append(dict(page=pg.idx, case=pg.case, sub="tile-xobject", ordinal=-2, key=f"x{pim}", origin="XObject",
                     filters="", mask="None", w=10, h=10, a=10, b=0, c=0, d=10, e=2, f=2,
                     ppiU=g(Decimal(72)), ppiV=g(Decimal(72)), ppiMin=g(Decimal(72)), ppiMax=g(Decimal(72)),
                     det=100.0, userunit=1, callbacks="?", marker=0, cs="DeviceRGB",
                     note="image inside a tiling pattern; number of device paints is observed, not assumed"))
    ROWS.append(dict(page=pg.idx, case=pg.case, sub="tile-inline", ordinal=-2, key="i:?:0", origin="Inline",
                     filters="", mask="None", w=2, h=2, a=5, b=0, c=0, d=5, e=12, f=12,
                     ppiU=g(Decimal(28.8)), ppiV=g(Decimal(28.8)), ppiMin=g(Decimal(28.8)), ppiMax=g(Decimal(28.8)),
                     det=25.0, userunit=1, callbacks="?", marker=0, cs="DeviceRGB",
                     note="inline image inside a pattern: container identity not announced by any Do operator"))

    # 10 annotations -------------------------------------------------------
    pg = new_page("annotations")
    aim = image(pdf, 10, 10, grad(10, 10))
    ap1 = pdf.stream(f"/Type /XObject /Subtype /Form /BBox [0 0 50 50] /Resources << /XObject << /AI {aim} 0 R >> >>",
                     b"q 50 0 0 50 0 0 cm /AI Do Q\n")
    ap2 = pdf.stream(f"/Type /XObject /Subtype /Form /BBox [0 0 40 40] /Resources << /XObject << /AI {aim} 0 R >> >>",
                     b"q 40 0 0 40 0 0 cm /AI Do Q\n")
    stamp = pdf.add(f"<< /Type /Annot /Subtype /Stamp /Rect [10 100 60 150] /F 4 /AP << /N {ap1} 0 R >> >>")
    widget = pdf.add(f"<< /Type /Annot /Subtype /Widget /FT /Btn /T (w1) /Rect [100 100 140 140] /F 4 /AP << /N {ap2} 0 R >> >>")
    pg.annots += [stamp, widget]
    pg.expect("stamp-appearance", f"x{aim}", "XObject", "", "None", 10, 10, (50, 0, 0, 50, 10, 100), "?", cs="DeviceRGB",
              note="annotation appearance: the Do is on the AP form; container is the AP form")
    pg.expect("widget-appearance", f"x{aim}", "XObject", "", "None", 10, 10, (40, 0, 0, 40, 100, 100), "?", cs="DeviceRGB")

    # 11 optional content --------------------------------------------------
    pg = new_page("ocg")
    ocg_on = pdf.add("<< /Type /OCG /Name (On) >>")
    ocg_off = pdf.add("<< /Type /OCG /Name (Off) >>")
    pdf.set(cat, f"<< /Type /Catalog /Pages {pages} 0 R /OCProperties << /OCGs [{ocg_on} 0 R {ocg_off} 0 R] "
                 f"/D << /Order [{ocg_on} 0 R {ocg_off} 0 R] /ON [{ocg_on} 0 R] /OFF [{ocg_off} 0 R] >> >> >>")
    oc_im = [image(pdf, 10, 10, grad(10, 10), extra=f"/OC {o} 0 R") for o in (ocg_on, ocg_off)]
    plain = image(pdf, 10, 10, grad(10, 10))
    pg.xobj.update(Von=oc_im[0], Voff=oc_im[1], Plain=plain)
    pg.props.update(oc1=ocg_on, oc2=ocg_off)
    pg.place("xobject-oc-visible", "Von", oc_im[0], (30, 0, 0, 30, 10, 150), 10, 10, cs="DeviceRGB")
    pg.place("xobject-oc-hidden", "Voff", oc_im[1], (30, 0, 0, 30, 50, 150), 10, 10, cb="0", cs="DeviceRGB",
             note="/OC hidden on the XObject: the Do operator never reaches op_Do_image")
    pg.ops.append("/OC /oc1 BDC")
    pg.place("mc-visible", "Plain", plain, (30, 0, 0, 30, 90, 150), 10, 10, cs="DeviceRGB")
    pg.ops.append("EMC /OC /oc2 BDC")
    pg.place("mc-hidden", "Plain", plain, (30, 0, 0, 30, 130, 150), 10, 10, cb="0", cs="DeviceRGB",
             note="hidden by marked content: op_Do_image IS called, no device callback follows")
    pg.ops.append("EMC")

    # 12 Type 3 glyph -----------------------------------------------------------
    pg = new_page("type3")
    cp = pdf.stream("", b"1000 0 0 0 1000 1000 d1\nq 1000 0 0 1000 0 0 cm\nBI /W 8 /H 8 /IM true /BPC 1 /D [1 0] ID " + bytes([0xF0, 0x0F] * 4) + b"\nEI Q\n")
    t3 = pdf.add(f"<< /Type /Font /Subtype /Type3 /FontBBox [0 0 1000 1000] /FontMatrix [0.001 0 0 0.001 0 0] "
                 f"/CharProcs << /a {cp} 0 R >> /Encoding << /Type /Encoding /Differences [97 /a] >> "
                 f"/FirstChar 97 /LastChar 97 /Widths [1000] /Resources << >> >>")
    pg.fonts["T3"] = t3
    pg.ops.append("BT /T3 40 Tf 20 100 Td (aa) Tj ET")
    ROWS.append(dict(page=pg.idx, case=pg.case, sub="glyph-inline-stencil", ordinal=-2, key="i:?:?", origin="Unknown",
                     filters="", mask="Stencil", w=8, h=8, a=40, b=0, c=0, d=40, e=20, f=100,
                     ppiU=g(Decimal(14.4)), ppiV=g(Decimal(14.4)), ppiMin=g(Decimal(14.4)), ppiMax=g(Decimal(14.4)),
                     det=1600.0, userunit=1, callbacks="?", marker=0, cs="",
                     note="Type 3 glyph procedures run on a different processor: identity cannot come from op_BI"))

    # 13 UserUnit ---------------------------------------------------------------
    pg = new_page("userunit", userunit=2)
    uim = image(pdf, 200, 200, flate(grad(200, 200)), filt="/FlateDecode")
    pg.xobj.update(U=uim)
    pg.place("userunit2-100x100-uu", "U", uim, (100, 0, 0, 100, 10, 10), 200, 200, "FlateDecode", cs="DeviceRGB",
             note="UserUnit 2: 100 user units = 200/72 in; expected ppi 72 if UserUnit is honoured, 144 if ignored")

    # 14 cropbox origin ------------------------------------------------------------
    pg = new_page("cropbox_origin", w=300, h=300, extra="/CropBox [50 60 250 260]")
    pg.xobj.update(M=M, A=A)
    pg.place("marker-in-crop", "M", M, (60, 0, 0, 60, 70, 200), 2, 2, marker=1, cs="DeviceRGB")
    pg.place("half-outside-crop", "A", A, (100, 0, 0, 100, 20, 30), 300, 300, "FlateDecode", cs="DeviceRGB",
             note="partly outside the CropBox; placement geometry differs from clipped bounds")
    pg.place("fully-outside-crop", "A", A, (40, 0, 0, 40, 5, 5), 300, 300, "FlateDecode", cb="?", cs="DeviceRGB")

    # 15 rotate 90 -------------------------------------------------------------------
    pg = new_page("rotate90", w=300, h=200, extra="/Rotate 90")
    pg.xobj.update(M=M)
    pg.place("marker-rotate90", "M", M, (60, 0, 0, 60, 30, 100), 2, 2, marker=1, cs="DeviceRGB")
    pg.place("marker-rotate90-mirrored", "M", M, (-60, 0, 0, 60, 200, 30), 2, 2, marker=1, cs="DeviceRGB")

    # 16 clipping / soft mask --------------------------------------------------------------
    pg = new_page("clip_softmask")
    cim = image(pdf, 20, 20, grad(20, 20))
    smform = pdf.stream(f"/Type /XObject /Subtype /Form /BBox [0 0 200 200] /Group << /S /Transparency /CS /DeviceGray >> "
                        f"/Resources << /XObject << /MI {cim} 0 R >> >>", b"q 100 0 0 100 0 0 cm /MI Do Q\n")
    gsm = pdf.add(f"<< /Type /ExtGState /SMask << /Type /Mask /S /Luminosity /G {smform} 0 R >> >>")
    gsn = pdf.add("<< /Type /ExtGState /SMask /None >>")
    pg.gs.update(GS=gsm, GN=gsn)
    pg.xobj.update(C=cim)
    pg.ops.append("q 0 0 20 20 re W n")
    pg.place("clipped-away", "C", cim, (40, 0, 0, 40, 100, 100), 20, 20, cb="?", cs="DeviceRGB",
             note="fully outside the clip: MuPDF still calls the device; the scanner drops the object")
    pg.ops.append("Q q 100 100 20 40 re W n")
    pg.place("half-clipped", "C", cim, (40, 0, 0, 40, 100, 100), 20, 20, cs="DeviceRGB",
             note="partly clipped: bounds are clipped, placement is not")
    pg.ops.append("Q /GS gs")
    pg.place("under-softmask", "C", cim, (40, 0, 0, 40, 10, 150), 20, 20, cb="?", cs="DeviceRGB")
    under_row = ROWS.pop()  # MuPDF paints the soft-mask definition BEFORE the masked image: rows are in device order
    ROWS.append(dict(page=pg.idx, case=pg.case, sub="softmask-definition-image", ordinal=-2, key=f"x{cim}", origin="XObject",
                     filters="", mask="None", w=20, h=20, a=100, b=0, c=0, d=100, e=0, f=0,
                     ppiU=g(Decimal(14.4)), ppiV=g(Decimal(14.4)), ppiMin=g(Decimal(14.4)), ppiMax=g(Decimal(14.4)),
                     det=10000.0, userunit=1, callbacks="?", marker=0, cs="DeviceRGB",
                     note="image painted inside a soft-mask definition: the production scanner ignores it"))
    ROWS.append(under_row)
    pg.ops.append("/GN gs")

    # 17, 18 reuse across pages ---------------------------------------------------------
    for case, y in (("reuse_a", 10), ("reuse_b", 100)):
        pg = new_page(case)
        pg.xobj.update(S=S)
        pg.place("shared-S", "S", S, (30, 0, 0, 30, 20, y), 20, 20, "FlateDecode", cs="DeviceRGB")

    # 19 broken inputs: must never crash the scanner or leak MuPDF objects ---------------------
    pg = new_page("broken")
    bad = image(pdf, 10, 10, b"this is not a flate stream", filt="/FlateDecode")
    pg.xobj.update(Bad=bad)
    pg.place("corrupt-flate-data", "Bad", bad, (40, 0, 0, 40, 10, 150), 10, 10, "FlateDecode", cb="?", cs="DeviceRGB",
             note="undecodable image data: the paint may or may not reach the device")
    pg.ops.append("q 40 0 0 40 60 150 cm /Missing Do Q")  # name absent from /Resources
    # malformed image dictionaries (Phase 7.1): must yield Malformed/Unavailable metadata, never a crash
    neg = pdf.stream("/Type /XObject /Subtype /Image /Width -5 /Height 10 /ColorSpace /DeviceRGB "
                     "/BitsPerComponent 8", bytes(300))
    noh = pdf.stream("/Type /XObject /Subtype /Image /Width 10 /ColorSpace /DeviceRGB /BitsPerComponent 8",
                     bytes(300))
    bpc7 = pdf.stream("/Type /XObject /Subtype /Image /Width 10 /Height 10 /ColorSpace /DeviceRGB "
                      "/BitsPerComponent 7", bytes(300))
    nocs = pdf.stream("/Type /XObject /Subtype /Image /Width 10 /Height 10 /ColorSpace /NoSuchSpace "
                      "/BitsPerComponent 8", bytes(300))
    short = image(pdf, 10, 10, bytes(17))  # 17 of the 300 sample bytes present
    pg.xobj.update(Neg=neg, NoH=noh, Bpc7=bpc7, NoCS=nocs, Short=short)
    for i, (sub, name, x, w, h) in enumerate((("negative-width", "Neg", neg, -5, 10),
                                              ("missing-height", "NoH", noh, 10, 0),
                                              ("invalid-bpc-7", "Bpc7", bpc7, 10, 10),
                                              ("unknown-colorspace", "NoCS", nocs, 10, 10),
                                              ("short-stream", "Short", short, 10, 10))):
        m = (20, 0, 0, 20, 10 + 30 * i, 40)
        pg.ops.append(f"q {' '.join(fmt(v) for v in m)} cm /{name} Do Q")
        ROWS.append(dict(page=pg.idx, case=pg.case, sub=sub, ordinal=-1, key=f"x{x}", origin="XObject", filters="",
                         mask="None", w=w, h=h, a=m[0], b=m[1], c=m[2], d=m[3], e=m[4], f=m[5],
                         ppiU="", ppiV="", ppiMin="", ppiMax="", det="", userunit=1, callbacks="?", marker=0,
                         cs="", note="malformed image dictionary or stream: observational, must not crash"))
    # numeric overflow: 1e39 is a valid PDF number but overflows MuPDF's float matrix
    pg.place("float-overflow-matrix", "Bad", bad, (10 ** 39, 0, 0, 10 ** 39, 0, 0), 10, 10, "FlateDecode", cb="?",
             cs="DeviceRGB", note="matrix overflows float32 inside MuPDF: observational, must not crash")
    pg.ops.append(b"q 30 0 0 30 110 150 cm\nBI /W 4 /H 4 /BPC 8 /CS /RGB ID abc\nEI Q")  # truncated inline data: MuPDF stops parsing this stream here, so it stays LAST

    for pg in P:
        pg.build()
    pdf.set(pages, f"<< /Type /Pages /Count {len(P)} /Kids [" + " ".join(f"{p.obj} 0 R" for p in P) + "] "
            "/MediaBox [0 0 200 200] >>")
    if b"OCProperties" not in pdf.objs[cat]:
        pdf.set(cat, f"<< /Type /Catalog /Pages {pages} 0 R >>")
    # Per-page MediaBox for pages with a different size
    for pg in P:
        if (pg.w, pg.h) != (200, 200):
            b = pdf.objs[pg.obj].decode("latin-1")
            pdf.set(pg.obj, b.replace("/Type /Page ", f"/Type /Page /MediaBox [0 0 {pg.w} {pg.h}] ", 1))
    pdf.write(OUT_PDF, cat)


def write_csv():
    cols = ["page", "case", "sub", "ordinal", "key", "origin", "filters", "mask", "w", "h", "a", "b", "c", "d", "e", "f",
            "ppiU", "ppiV", "ppiMin", "ppiMax", "det", "userunit", "callbacks", "marker", "cs", "note"]
    with open(OUT_CSV, "w", newline="", encoding="utf-8") as fh:
        wr = csv.DictWriter(fh, fieldnames=cols, lineterminator="\n")
        wr.writeheader()
        for r in ROWS:
            wr.writerow({k: r.get(k, "") for k in cols})


def build_perf():
    """100 pages x 50 placements of 20 shared XObjects (Flate RGB 64x64) plus 100 inline images."""
    pdf = Pdf()
    cat, pages = pdf.reserve(), pdf.reserve()
    imgs = [image(pdf, 64, 64, flate(grad(64, 64)), filt="/FlateDecode") for _ in range(20)]
    kids = []
    inline = b"BI /W 4 /H 4 /BPC 8 /CS /RGB ID " + grad(4, 4) + b"\nEI\n"
    for p in range(100):
        ops = bytearray()
        for k in range(50):
            x, y = 10 + (k % 10) * 18, 10 + (k // 10) * 36
            ops += f"q 16 0 0 16 {x} {y} cm /I{k % 20} Do Q\n".encode()
        for k in range(1):
            ops += b"q 10 0 0 10 5 190 cm\n" + inline + b"Q\n"
        c = pdf.stream("", bytes(ops))
        res = "/XObject << " + " ".join(f"/I{i} {x} 0 R" for i, x in enumerate(imgs)) + " >>"
        kids.append(pdf.add(f"<< /Type /Page /Parent {pages} 0 R /MediaBox [0 0 200 200] /Contents {c} 0 R /Resources << {res} >> >>"))
    pdf.set(pages, f"<< /Type /Pages /Count {len(kids)} /Kids [" + " ".join(f"{k} 0 R" for k in kids) + "] >>")
    pdf.set(cat, f"<< /Type /Catalog /Pages {pages} 0 R >>")
    pdf.write(OUT_PERF, cat)


if __name__ == "__main__":
    import sys
    if len(sys.argv) == 3 and sys.argv[1] == "--out":
        OUT_DIR = Path(sys.argv[2]).resolve()
        OUT_DIR.mkdir(parents=True, exist_ok=True)
        OUT_PDF, OUT_CSV, OUT_PERF = (OUT_DIR / q.name for q in (OUT_PDF, OUT_CSV, OUT_PERF))
    elif len(sys.argv) != 1:
        sys.exit("usage: generate_phase7_images.py [--out DIR]")
    build_main()
    write_csv()
    build_perf()
    print("wrote", OUT_PDF.name, OUT_CSV.name, OUT_PERF.name, len(ROWS), "expectation rows")
