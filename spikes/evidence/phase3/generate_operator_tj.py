"""Create the evidence-only TJ/unsupported-text-operator fixture (stdlib only)."""
from pathlib import Path

root = Path(__file__).resolve().parent
objects = [
    b"<< /Type /Catalog /Pages 2 0 R >>",
    b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 240] "
    b"/Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>",
    b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
]
content = (
    b"0 0 0 1 k BT /F1 24 Tf 40 170 Td [(T) -30 (J)] TJ ET\n"
    b"0 0 0 1 k BT /F1 24 Tf 3 Tr 40 120 Td (INVISIBLE) Tj ET\n"
    b"0 0 0 1 k BT /F1 24 Tf 7 Tr 40 75 Td (CLIP ONLY) Tj ET\n"
)
objects.append(b"<< /Length " + str(len(content)).encode() +
               b" >>\nstream\n" + content + b"endstream")
data = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
offsets = [0]
for number, obj in enumerate(objects, 1):
    offsets.append(len(data))
    data.extend(f"{number} 0 obj\n".encode() + obj + b"\nendobj\n")
xref = len(data)
data.extend(f"xref\n0 {len(offsets)}\n0000000000 65535 f \n".encode())
for offset in offsets[1:]:
    data.extend(f"{offset:010d} 00000 n \n".encode())
data.extend(f"trailer\n<< /Size {len(offsets)} /Root 1 0 R >>\n"
            f"startxref\n{xref}\n%%EOF\n".encode())
(root / "operator_tj.pdf").write_bytes(data)
