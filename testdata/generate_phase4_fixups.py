"""Purpose-built Phase 4 Part B fixtures for the bleed fix-up modes.

Python stdlib only; deterministic bytes. Run with:
  "C:\\Program Files\\LibreOffice\\program\\python.exe" -I generate_phase4_fixups.py

Every fixture, its target mode and the documented expected result:

| file                            | mode tested | expected result |
|---------------------------------|-------------|-----------------|
| bleed_fix_mirror_spot.pdf       | mirror      | FIXED: page gains 3 mm bleed; TrimBox raw unchanged; BleedBox = TrimBox +/- 8.50394 pt; bleed-missing and bleed-box-small 1 -> 0; inside-trim plates 0%; strips <= 0.5%; SpotBlue plate kept |
| bleed_fix_overprint_edge.pdf    | mirror      | FIXED: mirrored copy of the overprinted edge object keeps op=true; everything as above |
| bleed_fix_transparency_edge.pdf | mirror      | FIXED: transparency-group edge object mirrored; strips <= 0.5%; ca 0.5 preserved |
| bleed_fix_rotated_edge.pdf      | mirror      | FIXED: /Rotate 90 kept; raw TrimBox [35 47 375 284] unchanged; corrected boxes consistent; strips <= 0.5% |
| bleed_fix_flat_edges.pdf        | extend      | FIXED: four bleed strips filled with the detected flat CMYK color; inside trim 0% |
| bleed_skip_spot_edge.pdf        | extend      | SKIPPED: "the artwork along the left edge is the spot color \"SpotBlue\"" |
| bleed_skip_gradient_edge.pdf    | extend      | SKIPPED: "the artwork along the left edge is not one flat color" |
| bleed_fix_single_bg_rect.pdf    | scale       | FIXED: the single background rect scaled about the trim center to cover the bleed box; trim content changes BY DESIGN (no plate compare) |
| bleed_fix_single_bg_image.pdf   | scale       | FIXED: as above with a full-page image background |
| bleed_skip_bg_plus_fg.pdf       | scale       | SKIPPED: "scale artwork needs exactly one painted background and nothing else on the page; this page has 2 painted objects" |
| bleed_skip_no_trim.pdf          | all         | SKIPPED: "no TrimBox; a trim cannot be inferred" |
| bleed_skip_already.pdf          | all         | SKIPPED: "the BleedBox already extends about 3.0 mm beyond the trim and no artwork is missing bleed" |
| bleed_skip_partial.pdf          | all         | SKIPPED: "artwork already extends 1.0 pt past the right trim edge; adding bleed would double it" |
| bleed_skip_annots.pdf           | all         | SKIPPED: "the page has annotations; ..." |
| bleed_skip_pagegroup.pdf        | all         | SKIPPED: "the page has a page-level transparency group; ..." |
| bleed_mixed_2page.pdf           | mirror      | Page 1 FIXED (spot background), page 2 SKIPPED ("no TrimBox; a trim cannot be inferred") |
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parent

MM3 = 8.50394  # 3 mm in points, the Label flexo profile minimum


def stm(body, fields=b""):
    return b"<< " + fields + b" /Length " + str(len(body)).encode() + b" >>\nstream\n" + body + b"\nendstream"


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
    data.extend(f"trailer\n<< /Size {len(offsets)} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode())
    (ROOT / name).write_bytes(data)
    print("wrote", name)


TRIM = b"20 20 220 220"
font = b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"
gradient_function = (b"<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] "
                     b"/C1 [1 0.7 0 0] /N 1 >>")


def page(contents_ref, extra=b""):
    return (b"<< /Type /Page /Parent 2 0 R /MediaBox [20 20 220 220] "
            b"/CropBox [20 20 220 220] /TrimBox [" + TRIM + b"] "
            b"/BleedBox [" + TRIM + b"] /Contents " + contents_ref + b" " + extra + b">>")


# 1. mirror pass: spot background to the trim edge + black edge text (inherited resources).
# Objects: 1 catalog, 2 pages, 3 page, 4 content, 5 font, 6 spot colorspace, 7 function.
write("bleed_fix_mirror_spot.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 /Resources << "
    b"/Font << /F1 5 0 R >> /ColorSpace << /Spot 6 0 R >> "
    b"/ExtGState << /OP1 << /OP true /op true /OPM 1 >> /Half << /ca 0.5 >> >> >> >>",
    page(b"4 0 R"),
    stm(b"/Spot cs 1 sc 20 20 200 200 re f\n"
        b"0 0 0 1 k BT /F1 20 Tf 26 192 Td (EDGE TEXT) Tj ET\n"),
    font,
    b"[ /Separation /SpotBlue /DeviceCMYK 7 0 R ]",
    gradient_function,
])

# 2. mirror pass: overprint at an edge. 1 catalog, 2 pages, 3 page, 4 content.
write("bleed_fix_overprint_edge.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 /Resources << /ExtGState << /OP1 "
    b"<< /OP true /op true /OPM 1 >> >> >> >>",
    page(b"4 0 R"),
    stm(b"1 0 0 0 k 20 20 200 200 re f\n"
        b"q /OP1 gs 0 0 0 1 k 20 150 40 40 re f Q\n"),
])

# 3. mirror pass: transparency group Form XObject at an edge.
# 1 catalog, 2 pages, 3 page, 4 content, 5 group form, 6 spot colorspace, 7 function.
write("bleed_fix_transparency_edge.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 /Resources << /XObject << /Grp 5 0 R >> "
    b"/ColorSpace << /Spot 6 0 R >> /ExtGState << /Half << /ca 0.5 >> >> >> >>",
    page(b"4 0 R"),
    stm(b"/Grp Do\n"),
    stm(b"q /Half gs /Spot cs 1 sc 20 20 200 200 re f Q\n"
        b"q 1 0 0 0 k 20 30 60 70 re f Q\n",
        b"/Type /XObject /Subtype /Form /FormType 1 /BBox [20 20 220 220] "
        b"/Group << /S /Transparency /CS /DeviceCMYK /I true >> "
        b"/Resources << /ColorSpace << /Spot 6 0 R >> /ExtGState << /Half << /ca 0.5 >> >> >>"),
    b"[ /Separation /SpotBlue /DeviceCMYK 7 0 R ]",
    gradient_function,
])

# 4. mirror pass: rotated page WITH edge artwork (the Part A rotated fixture had none).
# 1 catalog, 2 pages, 3 page, 4 font, 5 content.
write("bleed_fix_rotated_edge.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 /Resources << /Font << /F1 4 0 R >> >> >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 420 320] /CropBox [20 30 400 300] "
    b"/TrimBox [35 47 375 284] /BleedBox [35 47 375 284] /Rotate 90 /Contents 5 0 R >>",
    font,
    stm(b"0 0.8 0.9 0 k 35 47 340 237 re f\n"          # full-trim background = edge artwork
        b"0 0 0 1 k 35 260 120 20 re f\n"              # black block reaching the top trim edge
        b"0 0 0 1 k BT /F1 18 Tf 40 55 Td (ROT EDGE) Tj ET\n"),
])

# 5. extend pass: one flat process color along every edge. 1, 2, 3 page, 4 content.
write("bleed_fix_flat_edges.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    page(b"4 0 R"),
    stm(b"0.1 0.8 0.2 0 k 20 20 200 200 re f\n"),
])

# 6. extend skip: the edge color is a spot. 1, 2, 3 page, 4 spot, 5 content, 6 function.
write("bleed_skip_spot_edge.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 /Resources << /ColorSpace << /Spot 4 0 R >> >> >>",
    page(b"5 0 R"),
    b"[ /Separation /SpotBlue /DeviceCMYK 6 0 R ]",
    stm(b"/Spot cs 1 sc 20 20 200 200 re f\n"),
    gradient_function,
])

# 7. extend skip: a gradient (shading) along the edges. 1, 2, 3 page, 4 shading, 5 content.
write("bleed_skip_gradient_edge.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 /Resources << /Shading << /Gr 4 0 R >> >> >>",
    page(b"5 0 R"),
    b"<< /ShadingType 2 /ColorSpace /DeviceCMYK /Coords [20 20 220 220] "
    b"/Function 6 0 R /Extend [true true] >>",
    stm(b"q 20 20 200 200 re W n /Gr sh Q\n"),
    b"<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0.7 0 0] /N 1 >>",
])

# 8. scale pass: single filled rectangle background. 1, 2, 3 page, 4 content.
write("bleed_fix_single_bg_rect.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    page(b"4 0 R"),
    stm(b"0.9 0.1 0.1 0 k 20 20 200 200 re f\n"),
])

# 9. scale pass: single full-page image background (16x16 RGB, two color bands).
# 1 catalog, 2 pages, 3 page, 4 image, 5 content.
image_bytes = bytes(bytearray([200, 30, 30] * 128 + [30, 30, 200] * 128))
image_stream = stm(image_bytes,
                   b"/Type /XObject /Subtype /Image /Width 16 /Height 16 "
                   b"/ColorSpace /DeviceRGB /BitsPerComponent 8")
write("bleed_fix_single_bg_image.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 /Resources << /XObject << /Bg 4 0 R >> >> >>",
    page(b"5 0 R"),
    image_stream,
    stm(b"q 200 0 0 200 20 20 cm /Bg Do Q\n"),
])

# 10. scale skip: background plus foreground text. 1, 2, 3 page, 4 content, 5 font.
write("bleed_skip_bg_plus_fg.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 /Resources << /Font << /F1 5 0 R >> >> >>",
    page(b"4 0 R"),
    stm(b"0.9 0.1 0.1 0 k 20 20 200 200 re f\n"
        b"0 0 0 1 k BT /F1 20 Tf 60 100 Td (HELLO) Tj ET\n"),
    font,
])

# 11. skip for every mode: no TrimBox. 1, 2, 3 page, 4 content.
write("bleed_skip_no_trim.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [20 20 220 220] /CropBox [20 20 220 220] "
    b"/Contents 4 0 R >>",
    stm(b"0 0 0 1 k 20 20 200 200 re f\n"),
])

# 12. skip: already has 3 mm bleed with artwork covering it. 1, 2, 3 page, 4 content.
already_box = ("[" + " ".join(str(v) for v in (20 - MM3, 20 - MM3, 220 + MM3, 220 + MM3)) + "]").encode()
already_rect = (" ".join(str(v) for v in (20 - MM3, 20 - MM3, 220 + MM3 - (20 - MM3), 220 + MM3 - (20 - MM3)))).encode()
write("bleed_skip_already.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox " + already_box + b" /CropBox " + already_box +
    b" /TrimBox [20 20 220 220] /BleedBox " + already_box + b" /Contents 4 0 R >>",
    stm(b"0 0 0 1 k " + already_rect + b" re f\n"),
])

# 13. skip: artwork pokes 1 pt past the right trim edge (partial bleed). 1, 2, 3, 4.
write("bleed_skip_partial.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    page(b"4 0 R"),
    stm(b"0 0 0 1 k 20 20 200 200 re f\n0 1 1 0 k 150 60 71 80 re f\n"),
])

# 14. skip: a link annotation on the page. 1, 2, 3 page, 4 content, 5 annot.
write("bleed_skip_annots.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    page(b"4 0 R", b"/Annots [5 0 R]"),
    stm(b"0 0 0 1 k 20 20 200 200 re f\n"),
    b"<< /Type /Annot /Subtype /Link /Rect [30 30 90 60] /Border [0 0 0] >>",
])

# 15. skip: page-level transparency group. 1, 2, 3 page, 4 content.
write("bleed_skip_pagegroup.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    page(b"4 0 R", b"/Group << /S /Transparency /CS /DeviceRGB /I true >>"),
    stm(b"0 0 0 1 k 20 20 200 200 re f\n"),
])

# 16. two-page document: page 1 fixable, page 2 without TrimBox.
# 1 catalog, 2 pages, 3 page1, 4 page2, 5 spot colorspace, 6 content1, 7 content2, 8 function.
write("bleed_mixed_2page.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [20 20 220 220] /CropBox [20 20 220 220] "
    b"/TrimBox [20 20 220 220] /BleedBox [20 20 220 220] /Contents 6 0 R "
    b"/Resources << /ColorSpace << /Spot 5 0 R >> >> >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [20 20 220 220] /CropBox [20 20 220 220] "
    b"/Contents 7 0 R >>",
    b"[ /Separation /SpotBlue /DeviceCMYK 8 0 R ]",
    stm(b"/Spot cs 1 sc 20 20 200 200 re f\n"),
    stm(b"0 0 0 1 k 20 20 200 200 re f\n"),
    gradient_function,
])

if __name__ == "__main__":
    print("expected results are documented in the module docstring")
