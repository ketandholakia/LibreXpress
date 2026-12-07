"""Create rotated five-box and unrotated absent-box fixtures."""
from pathlib import Path

content = b"0 0 0 1 k 60 80 50 50 re f\n"


def create(filename, page):
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        (page + b" /Resources << >> /Contents 4 0 R >>"),
        f"<< /Length {len(content)} >>\nstream\n".encode() + content + b"endstream",
    ]
    output = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offsets = [0]
    for index, obj in enumerate(objects, 1):
        offsets.append(len(output))
        output += f"{index} 0 obj\n".encode() + obj + b"\nendobj\n"
    xref = len(output)
    output += b"xref\n0 5\n0000000000 65535 f \n"
    for pos in offsets[1:]:
        output += f"{pos:010d} 00000 n \n".encode()
    output += f"trailer\n<< /Root 1 0 R /Size 5 >>\nstartxref\n{xref}\n%%EOF\n".encode()
    (Path(__file__).parent / filename).write_bytes(output)


create("page_boxes_phase2.pdf",
       b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 420 320] "
       b"/CropBox [20 30 400 300] /BleedBox [22 34 394 298] "
       b"/TrimBox [35 47 375 284] /ArtBox [55 67 362 263] /Rotate 90")
create("page_boxes_missing.pdf",
       b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 420 320] /CropBox [20 30 400 300]")
