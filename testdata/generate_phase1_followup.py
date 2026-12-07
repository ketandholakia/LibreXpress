"""Reproducible Phase 1 ICC/escaping/overprint fixtures; Python stdlib only."""
from pathlib import Path
import zlib

HERE = Path(__file__).resolve().parent
COLOR = Path(r"C:\Windows\System32\spool\drivers\color")


class Pdf:
    def __init__(self):
        self.objects = []

    def add(self, value):
        self.objects.append(value if isinstance(value, bytes) else value.encode("latin1"))
        return len(self.objects)

    def stream(self, data, extra=""):
        packed = zlib.compress(data)
        return self.add(
            f"<< /Length {len(packed)} /Filter /FlateDecode {extra} >>\nstream\n".encode()
            + packed + b"\nendstream"
        )

    def write(self, name, root):
        out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
        offsets = [0]
        for index, value in enumerate(self.objects, 1):
            offsets.append(len(out))
            out.extend(f"{index} 0 obj\n".encode() + value + b"\nendobj\n")
        xref = len(out)
        out.extend(f"xref\n0 {len(offsets)}\n0000000000 65535 f \n".encode())
        for offset in offsets[1:]:
            out.extend(f"{offset:010d} 00000 n \n".encode())
        out.extend(f"trailer\n<< /Root {root} 0 R /Size {len(offsets)} >>\nstartxref\n{xref}\n%%EOF\n".encode())
        (HERE / name).write_bytes(out)


def make_icc():
    pdf = Pdf()
    rgb_profile = pdf.stream((COLOR / "sRGB Color Space Profile.icm").read_bytes(), "/N 3")
    cmyk_profile = pdf.stream((COLOR / "RSWOP.icm").read_bytes(), "/N 4")
    rgb_cs = pdf.add(f"[/ICCBased {rgb_profile} 0 R]")
    cmyk_cs = pdf.add(f"[/ICCBased {cmyk_profile} 0 R]")
    indexed_cs = pdf.add("[/Indexed /DeviceRGB 1 <FF00000000FF>]")
    def image(width, height, bpc, cs, data):
        stream = pdf.stream(data, f"/Type /XObject /Subtype /Image /Width {width} /Height {height} "
                          f"/BitsPerComponent {bpc} /ColorSpace {cs} 0 R")
        return stream
    images = {
        "RGBICC": image(300, 300, 8, rgb_cs, bytes([200, 0, 30]) * (300 * 300)),
        "CMYKICC": image(300, 300, 8, cmyk_cs, bytes([0, 100, 40, 10]) * (300 * 300)),
        "Indexed": image(300, 300, 8, indexed_cs, bytes([0]) * (300 * 300)),
        "Gray": image(300, 300, 8, pdf.add("/DeviceGray"), bytes([150]) * (300 * 300)),
        "Bitmap": image(300, 300, 1, pdf.add("/DeviceGray"), bytes([0xAA]) * (300 * 300 // 8)),
    }
    resources = pdf.add("<< /XObject << " + " ".join(f"/{name} {number} 0 R" for name, number in images.items())
                        + " >> >>")
    content = "\n".join(f"q 72 0 0 72 {40 + i * 85} 210 cm /{name} Do Q"
                        for i, name in enumerate(images)).encode()
    contents = pdf.stream(content)
    page = pdf.add(f"<< /Type /Page /Parent {len(pdf.objects) + 2} 0 R /MediaBox [0 0 500 400] "
                   f"/TrimBox [20 20 480 380] /BleedBox [10 10 490 390] "
                   f"/Resources {resources} 0 R /Contents {contents} 0 R >>")
    pages = pdf.add(f"<< /Type /Pages /Kids [{page} 0 R] /Count 1 >>")
    root = pdf.add(f"<< /Type /Catalog /Pages {pages} 0 R >>")
    pdf.write("image_icc.pdf", root)


def make_spot(name, overprint=False, filename="spot_special.pdf"):
    pdf = Pdf()
    # PDF name escapes allow punctuation and retain the exact spot name.
    pdf_name = "".join(f"#{ord(ch):02X}" if ch in ' &#<>"/' else ch for ch in name)
    tint = pdf.add("<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 0 0] /N 1 >>")
    cs = pdf.add(f"[/Separation /{pdf_name} /DeviceCMYK {tint} 0 R]")
    gs = pdf.add(f"<< /Type /ExtGState /OP {'true' if overprint else 'false'} "
                 f"/op {'true' if overprint else 'false'} >>")
    resources = pdf.add(f"<< /ColorSpace << /Spot {cs} 0 R >> /ExtGState << /GS {gs} 0 R >> >>")
    contents = pdf.stream(b"/GS gs /Spot cs 1 scn 100 100 100 100 re f\n")
    page = pdf.add(f"<< /Type /Page /Parent {len(pdf.objects) + 2} 0 R /MediaBox [0 0 300 300] "
                   f"/TrimBox [20 20 280 280] /BleedBox [10 10 290 290] "
                   f"/Resources {resources} 0 R /Contents {contents} 0 R >>")
    pages = pdf.add(f"<< /Type /Pages /Kids [{page} 0 R] /Count 1 >>")
    root = pdf.add(f"<< /Type /Catalog /Pages {pages} 0 R >>")
    pdf.write(filename, root)


if __name__ == "__main__":
    make_icc()
    make_spot('Test & "A" <B>')
    make_spot("DieCut", True, "diecut_overprint.pdf")
