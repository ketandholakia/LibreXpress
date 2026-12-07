"""Deterministic Phase 4 *spike* fixtures. Python stdlib only."""
from pathlib import Path

ROOT = Path(__file__).resolve().parent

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

page = (b"<< /Type /Page /Parent 2 0 R /MediaBox [20 20 220 220] "
        b"/CropBox [20 20 220 220] /TrimBox [20 20 220 220] "
        b"/BleedBox [20 20 220 220] /Contents ")
font = b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"
spot = b"[ /Separation /SpotBlue /DeviceCMYK 8 0 R ]"
function = b"<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0.7 0 0] /N 1 >>"
inherited = b"<< /Type /Pages /Kids [3 0 R 4 0 R 5 0 R] /Count 3 /Resources << " \
            b"/Font << /F1 6 0 R >> /ColorSpace << /Spot 7 0 R >> " \
            b"/ExtGState << /OP1 << /OP true /op true /OPM 1 >> /Half << /ca 0.5 >> >> >> >>"
write("phase4_bleed_cases.pdf", [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    inherited,
    page + b"9 0 R >>",
    page + b"10 0 R >>",
    page + b"11 0 R /Resources << /XObject << /Transparency 12 0 R >> "
        b"/Font << /F1 6 0 R >> /ColorSpace << /Spot 7 0 R >> >> >>",
    font, spot, function,
    stm(b"/Spot cs 1 sc 20 20 200 200 re f\n"
        b"0 0 0 1 k BT /F1 20 Tf 26 192 Td (EDGE TEXT) Tj ET\n"),
    stm(b"1 0 0 0 k 20 20 200 200 re f\n"
        b"q /OP1 gs 0 0 0 1 k 20 35 44 58 re f Q\n"),
    stm(b"/Transparency Do\n"),
    stm(b"q /Half gs /Spot cs 1 sc 20 20 200 200 re f Q\n"
        b"q 1 0 0 0 k 20 30 60 70 re f Q\n",
        b"/Type /XObject /Subtype /Form /FormType 1 /BBox [20 20 220 220] "
        b"/Group << /S /Transparency /CS /DeviceCMYK /I true >> "
        b"/Resources << /ColorSpace << /Spot 7 0 R >> "
        b"/ExtGState << /Half << /ca 0.5 >> >> >>"),
])
if __name__ == "__main__":
    print("wrote phase4_bleed_cases.pdf")
