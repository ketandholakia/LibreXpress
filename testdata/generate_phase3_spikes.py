"""Deterministic small PDFs for Phase 3 operator and color-filter spikes."""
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
form_content = b"0 0 0 1 k BT /F1 14 Tf 20 45 Td (BLACK FORM) Tj ET\n"
form = stream(b"/Type /XObject /Subtype /Form /FormType 1 /BBox [0 0 240 90]"
              b" /Resources << /Font << /F1 4 0 R >> >>", form_content)
page = b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 180] "
page_resource = b"/Resources << /XObject << /Fm1 5 0 R >> >> "
write("phase3_form_own_resources.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    page + page_resource + b"/Contents 6 0 R >>",
    font, form, stream(b"", b"q /Fm1 Do Q\n"),
])
write("phase3_inherited_resources.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 "
    b"/Resources << /Font << /F1 4 0 R >> >> >>",
    page + b"/Contents 5 0 R >>",
    font, stream(b"", b"0 0 0 1 k BT /F1 14 Tf 30 100 Td (BLACK INHERITED) Tj ET\n"),
])
write("phase3_shared_form.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R 7 0 R] /Count 2 >>",
    page + page_resource + b"/Contents 6 0 R >>",
    font, form, stream(b"", b"q /Fm1 Do Q\n"),
    page + page_resource + b"/Contents 8 0 R >>",
    stream(b"", b"q 1 0 0 1 0 60 cm /Fm1 Do Q\n"),
])

# A unique target name, unlike spot_dupes.pdf where both variants normalize to one plate.
# Both alternate functions are kept by the color filter; this fixture has one spot plate.
function = stream(b"/FunctionType 4 /Domain [0 1] /Range [0 1 0 1 0 1 0 1]",
                  b"{0 exch dup 0.9 mul exch dup 0.8 mul exch pop 0}")
write("phase3_spot_rename.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    page + b"/Resources << /ColorSpace << /Spot1 5 0 R >> >> /Contents 6 0 R >>",
    function,
    b"[ /Separation /Pantone#20185C /DeviceCMYK 4 0 R ]",
    stream(b"", b"/Spot1 cs 0.8 sc 40 40 120 60 re f\n"),
])
