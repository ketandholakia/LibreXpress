"""Generates the Phase 8.2 performance documents (small files; the exports they produce are NOT kept in the repo).
usage: python make_phase8_2_perf_pdfs.py <outDir>
  perf_a4.pdf    one A4 page: process CMYK blocks, text, a 3-stop-ish axial shading, a CMYK image, a spot-colour tint, hairlines
  perf_mixed.pdf three pages: A4 portrait, A3 landscape, a 1189x841 mm (A0) sheet - mixed sizes in one document"""
import os, sys, random, zlib

def build(pages):
    objs = []
    def add(b): objs.append(b); return len(objs)
    cat = add(b""); pg = add(b"")
    font = add(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")
    random.seed(7)
    w, h = 64, 64
    img = bytearray()
    for y in range(h):
        for x in range(w):
            img += bytes([(x * 4) & 255, (y * 4) & 255, random.randint(0, 255) if (x + y) % 7 == 0 else 40, 0])
    data = zlib.compress(bytes(img))
    imgo = add(b"<< /Type /XObject /Subtype /Image /Width 64 /Height 64 /ColorSpace /DeviceCMYK /BitsPerComponent 8 /Interpolate true /Filter /FlateDecode /Length %d >>\nstream\n" % len(data) + data + b"\nendstream")
    sh = add(b"<< /ShadingType 2 /ColorSpace /DeviceCMYK /Coords [0 0 1 0] /Function << /FunctionType 2 /Domain [0 1] /C0 [1 0 0 0] /C1 [0 0 1 0.3] /N 1 >> /Extend [true true] >>")
    tint = add(b"<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0.8 1 0] /N 1 >>")
    kids = []
    for (W, H) in pages:
        s = []
        s.append("1 0 0 0 k 20 20 %f %f re f" % (W / 4, H / 6))
        s.append("0 1 0 0 k %f 20 %f %f re f" % (W / 3, W / 4, H / 6))
        s.append("0 0 1 0 k %f 20 %f %f re f" % (W * 0.6, W / 4, H / 6))
        s.append("0 0 0 1 k 20 %f %f %f re f" % (H / 5, W / 2, H / 12))
        s.append("0.3 0.5 0.1 0.2 k %f %f %f %f re f" % (W * 0.55, H / 5, W * 0.35, H / 12))
        s.append("q %f 0 0 %f 30 %f cm /Im Do Q" % (W / 3, H / 5, H * 0.55))
        s.append("q %f %f %f %f re W n %f 0 0 %f %f %f cm /Sh sh Q" % (W * 0.45, H * 0.6, W / 2, H / 6, W / 2, H / 6, W * 0.45, H * 0.6))  # axial, clipped to its box
        s.append("/CS cs 0.7 scn %f %f %f %f re f" % (W * 0.1, H * 0.85, W * 0.3, H / 14))
        s.append("BT /F1 %f Tf 1 0 0 1 30 %f Tm 0 0 0 1 k (LibreXpress Phase 8.2 performance page %dx%d pt) Tj ET" % (max(12, W / 40), H - 60, W, H))
        for i in range(60):
            s.append("0 0 0 1 K %f w 20 %f m %f %f l S" % (0.1 + (i % 5) * 0.1, H * 0.78 + i * 0.7, W - 20, H * 0.78 + i * 0.7 + (i % 3)))
        s.append("0 0 0 0.6 K 0.25 w 1 0 0 1 0 0 cm %f %f m %f %f l S" % (10, 10, W - 10, H - 10))
        content = "\n".join(s).encode()
        c = add(b"<< /Length %d >>\nstream\n" % len(content) + content + b"\nendstream")
        res = b"<< /Font << /F1 %d 0 R >> /XObject << /Im %d 0 R >> /Shading << /Sh %d 0 R >> /ColorSpace << /CS [/Separation /Spot1 /DeviceCMYK %d 0 R] >> >>" % (font, imgo, sh, tint)
        p = add(b"<< /Type /Page /Parent %d 0 R /MediaBox [0 0 %f %f] /Contents %d 0 R /Resources %s >>" % (pg, W, H, c, res))
        kids.append(p)
    objs[pg - 1] = b"<< /Type /Pages /Kids [%s] /Count %d >>" % (b" ".join(b"%d 0 R" % k for k in kids), len(kids))
    objs[cat - 1] = b"<< /Type /Catalog /Pages %d 0 R >>" % pg
    out = bytearray(b"%PDF-1.7\n"); offs = []
    for i, o in enumerate(objs):
        offs.append(len(out)); out += b"%d 0 obj\n" % (i + 1) + o + b"\nendobj\n"
    x = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1)
    for o in offs: out += b"%010d 00000 n \n" % o
    out += b"trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, cat, x)
    return bytes(out)

d = sys.argv[1]; os.makedirs(d, exist_ok=True)
open(os.path.join(d, "perf_a4.pdf"), "wb").write(build([(595.276, 841.89)]))
open(os.path.join(d, "perf_mixed.pdf"), "wb").write(build([(595.276, 841.89), (1190.55, 841.89), (3370.39, 2383.94)]))
print("written", d)
