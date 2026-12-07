"""Reproducible Phase 3 fix-up fixtures (document-wide overprint, hairlines, spots).

Python stdlib only. Run from anywhere: `python generate_phase3_fixups.py`.
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def stream(dictionary, content):
    return (b"<< " + dictionary + b" /Length " + str(len(content)).encode()
            + b" >>\nstream\n" + content + b"\nendstream")


def write(name, objects):
    data = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offsets = [0]
    for i, obj in enumerate(objects, 1):
        offsets.append(len(data))
        data.extend(f"{i} 0 obj\n".encode() + obj + b"\nendobj\n")
    xref = len(data)
    data.extend(f"xref\n0 {len(offsets)}\n0000000000 65535 f \n".encode())
    for offset in offsets[1:]:
        data.extend(f"{offset:010d} 00000 n \n".encode())
    data.extend(f"trailer\n<< /Size {len(offsets)} /Root 1 0 R >>\n"
                f"startxref\n{xref}\n%%EOF\n".encode())
    (ROOT / name).write_bytes(data)


font = b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"


def form(content, bbox=b"[0 0 300 120]"):
    return stream(b"/Type /XObject /Subtype /Form /FormType 1 /BBox " + bbox
                  + b" /Resources << /Font << /F1 5 0 R >> >>", content)


# 1. A shared Form XObject used on two pages. A document-wide fix must rewrite the
#    single shared form, so both pages lose the finding.
write("phase3_black_text_form.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R 6 0 R] /Count 2 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /XObject << /Fm1 4 0 R >> >> /Contents 7 0 R >>",
    form(b"0 0 0 1 k BT /F1 20 Tf 20 45 Td (BLACK IN FORM) Tj ET"),
    font,
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /XObject << /Fm1 4 0 R >> >> /Contents 8 0 R >>",
    stream(b"", b"q /Fm1 Do Q\n"),
    stream(b"", b"q 1 0 0 1 0 120 cm /Fm1 Do Q\n"),
])

# 2. Hairlines at page level and inside an identity-transformed form. The 2 pt stroke
#    must be left exactly as it is. Preview counts 2, not 3.
write("phase3_hairlines.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /XObject << /Fm1 4 0 R >> >> /Contents 6 0 R >>",
    form(b"0 0 0 1 K 0.5 w 40 20 m 260 20 l S\n", b"[0 0 300 40]"),
    font,
    stream(b"", b"0 0 0 1 K 0.25 w 40 60 m 260 60 l S\n"
                b"0 0 0 1 K 2 w 40 100 m 260 100 l S\n"
                b"q 1 0 0 1 0 140 cm /Fm1 Do Q\n"),
])

# 3. Black text on a magenta rectangle. Overprinting removes the knockout, so the
#    Magenta plate legitimately changes under the glyphs while Black stays identical.
write("phase3_black_overlap.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>",
    font,
    stream(b"", b"0 1 0 0 k 40 40 220 140 re f\n"
                b"0 0 0 1 k BT /F1 96 Tf 80 120 Td (K) Tj ET\n"),
])

# 4. Text render modes: Tr 7 paints nothing (not a text object), Tr 4 paints the fill
#    and adds to the clip (the fix must preserve the clip), Tr 2 paints fill and stroke.
write("phase3_black_modes.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>",
    font,
    stream(b"", b"q 0 0 0 1 k BT /F1 24 Tf 7 Tr 40 190 Td (CLIP ONLY) Tj ET Q\n"
                b"q 0 0 0 1 k BT /F1 24 Tf 4 Tr 40 140 Td (FILL CLIP) Tj ET Q\n"
                b"0 0 0 1 K BT /F1 24 Tf 2 Tr 40 90 Td (FILL STROKE) Tj ET\n"),
])

# 5. A technical die-line spot used as a fill without overprint. The fix must set overprint
#    on the spot plate without changing the spot itself.
write("phase3_dieline.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /ColorSpace << /CS1 4 0 R >> >> /Contents 6 0 R >>",
    b"[ /Separation /DieCut /DeviceCMYK 5 0 R ]",
    b"<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 0 0] /N 1 >>",
    stream(b"", b"/CS1 cs 1 sc 40 40 220 140 re f\n"),
])

# 6. Two explicitly distinct Separation resources with the same visual ink; map
#    the first source name to the second (merge/alias without altering ink coverage).
write("phase3_spot_merge.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /ColorSpace << /CS1 4 0 R /CS2 5 0 R >> >> /Contents 7 0 R >>",
    b"[ /Separation /Pantone#20185C /DeviceCMYK 6 0 R ]",
    b"[ /Separation /PANTONE#20185#20C /DeviceCMYK 6 0 R ]",
    b"<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >>",
    stream(b"", b"/CS1 cs 1 sc 40 40 100 70 re f\n"
                b"/CS2 cs 1 sc 160 40 100 70 re f\n"),
])

# 7. A shared form painted with two different scales cannot safely receive one
#    form-local stroke width that satisfies both page-space requirements.
write("phase3_scaled_form.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /XObject << /Fm1 4 0 R >> >> /Contents 6 0 R >>",
    form(b"0 0 0 1 K 0.5 w 30 40 m 150 40 l S\n", b"[0 0 160 80]"),
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /XObject << /Fm1 4 0 R >> >> /Contents 7 0 R >>",
    stream(b"", b"q 2 0 0 2 0 0 cm /Fm1 Do Q\n"),
    stream(b"", b"q 0.5 0 0 0.5 0 0 cm /Fm1 Do Q\n"),
])

# 8. Tiling patterns are recursively cleaned by MuPDF but are not ordinary page
#    objects. The whole fix-up is conservatively skipped with an explicit reason.
write("phase3_tiling_pattern.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /Pattern << /P1 4 0 R >> >> /Contents 5 0 R >>",
    stream(b"/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 "
           b"/BBox [0 0 20 20] /XStep 20 /YStep 20 /Resources << >>",
           b"0 0 0 1 K 0.1 w 0 0 m 20 20 l S\n"),
    stream(b"", b"/Pattern cs /P1 scn 40 40 120 120 re f\n"
                b"0 0 0 1 K 0.25 w 40 190 m 160 190 l S\n"),
])


if __name__ == "__main__":
    print("wrote Phase 3 fix-up fixtures to", ROOT)
