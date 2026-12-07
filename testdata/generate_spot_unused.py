"""Reproducible fixture for the spot-unused rule; Python stdlib only.

spot_unused.pdf declares two spot colours on its page: PANTONE 485 C (painted by one
rectangle) and PANTONE 300 C (declared in the resources but never painted).
"""
from pathlib import Path
import zlib

HERE = Path(__file__).resolve().parent


class Pdf:
    def __init__(self):
        self.objects = []

    def add(self, value):
        self.objects.append(value.encode("latin1") if isinstance(value, str) else value)
        return len(self.objects)

    def stream(self, data):
        packed = zlib.compress(data)
        return self.add(
            f"<< /Length {len(packed)} /Filter /FlateDecode >>\nstream\n".encode()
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
        out.extend(
            f"trailer\n<< /Root {root} 0 R /Size {len(offsets)} >>\nstartxref\n{xref}\n%%EOF\n".encode()
        )
        (HERE / name).write_bytes(out)


def spot_space(name_escaped, cmyk):
    c0 = "0 0 0 0"
    c1 = " ".join(str(v) for v in cmyk)
    return (
        f"[/Separation /{name_escaped} /DeviceCMYK "
        f"<< /FunctionType 2 /Domain [0 1] /C0 [{c0}] /C1 [{c1}] /N 1 >>]"
    )


def make():
    pdf = Pdf()
    catalog = pdf.add("<< /Type /Catalog /Pages 2 0 R >>")
    pages = pdf.add("<< /Type /Pages /Kids [4 0 R] /Count 1 >>")
    content = pdf.stream(b"q /CS1 cs 1 scn 20 20 60 60 re f Q\n")
    assert (catalog, pages, content) == (1, 2, 3)
    pdf.add(
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
        "/Resources << /ColorSpace << "
        f"/CS0 {spot_space('PANTONE#20300#20C', [0, 0.5, 0.9, 0])} "
        f"/CS1 {spot_space('PANTONE#20485#20C', [0, 0.91, 0.76, 0])} "
        ">> >> "
        f"/Contents {content} 0 R >>"
    )
    pdf.write("spot_unused.pdf", catalog)


if __name__ == "__main__":
    make()
