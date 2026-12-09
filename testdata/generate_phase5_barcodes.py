"""Phase 5 spike fixtures. Stdlib only; run with LibreOffice python -I.

Needs build/phase5_barcode_spike.exe to encode the four master bitmaps using
MuPDF's bundled barcode writer. The PDF writer below uses no PDF packages.
Run from the repository root. Never modifies an existing customer PDF.
"""
from pathlib import Path
import subprocess
import zlib

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "testdata" / "phase5_barcodes.pdf"
ENCODER = ROOT / "build" / "phase5_barcode_spike.exe"
MASTERS = (
    ("ean13", "5901234123457"),
    ("code128", "PHASE5-128"),
    ("qrcode", "PHASE5-QR"),
    ("datamatrix", "PHASE5-DM"),
)


def pgm(kind, text):
    target = ROOT / "testdata" / ("phase5_" + kind + ".pgm")
    # Data Matrix has no selectable EC level; the default level 2 makes MuPDF's encoder fail for it.
    ec = ["0"] if kind == "datamatrix" else []
    subprocess.run([str(ENCODER), "--encode", kind, text, str(target)] + ec, check=True)
    data = target.read_bytes()
    head, size, maxval, pixels = data.split(b"\n", 3)  # "P5\nW H\n255\n<pixels>"
    assert head == b"P5" and maxval == b"255"
    w, h = (int(v) for v in size.split())
    assert len(pixels) == w * h and pixels.count(0) > 0
    target.unlink()
    return w, h, pixels


def nearest(w, h, pixels, factor):
    assert factor >= 1
    if factor == 1:
        return w, h, pixels
    rows = []
    for row in range(h):
        wide = bytes(value for value in pixels[row*w:(row+1)*w] for _ in range(factor))
        rows.extend([wide] * factor)
    return w * factor, h * factor, b"".join(rows)


class Pdf:
    def __init__(self):
        self.objects = []

    def add(self, data):
        self.objects.append(data if isinstance(data, bytes) else data.encode("ascii"))
        return len(self.objects)

    def stream(self, dictionary, data):
        encoded = zlib.compress(data)
        return self.add((dictionary + f" /Filter /FlateDecode /Length {len(encoded)} >>\nstream\n").encode()
                        + encoded + b"\nendstream")

    def write(self, catalog):
        data = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
        offsets = [0]
        for number, obj in enumerate(self.objects, 1):
            offsets.append(len(data))
            data.extend(f"{number} 0 obj\n".encode() + obj + b"\nendobj\n")
        start = len(data)
        data.extend(f"xref\n0 {len(offsets)}\n0000000000 65535 f \n".encode())
        for offset in offsets[1:]:
            data.extend(f"{offset:010d} 00000 n \n".encode())
        data.extend(f"trailer\n<< /Size {len(offsets)} /Root {catalog} 0 R >>\nstartxref\n{start}\n%%EOF\n".encode())
        OUT.write_bytes(data)


def expected_line(i, row, meta):
    """One line of phase5_barcodes_expected.txt for page i (row = description, meta = placement)."""
    tag, kind, mode = row[0], row[1], row[2]
    prefix = f"page {i}: {tag} — "
    if mode == "stripes":
        return prefix + "must not decode; negative artwork"
    if mode == "none":
        return prefix + "must not decode; blank page"
    text = next(t for k, t in MASTERS if k == kind)
    if tag == "short-quiet-zone":
        note = "quiet-zone defect; still may decode"
    elif tag == "tiny":
        note = "very small; measure minimum dpi"
    elif tag == "low-contrast":
        note = "low contrast; determine limit"
    elif mode == "raster":
        note = f"{meta[7]:.0f}x{meta[8]:.0f} effective ppi"
    else:
        note = "verify at tested dpi"
    return prefix + f"expected {kind} text {text}; {note}"


def main():
    pdf = Pdf()
    pages = pdf.add("<< /Type /Pages /Kids [] /Count 0 >>")
    page_ids = []
    descriptions = []
    for kind, text in MASTERS:
        w, h, pixels = pgm(kind, text)
        # Some writers return pixels with a quiet zone; keep it for the good cases.
        for mode in ("vector", "raster"):
            descriptions.append((f"{kind}-{mode}", kind, mode, w, h, pixels, {}))
    for tag, kind, mode, options in (
        ("rotated-bars", "code128", "vector", {"rotate_bars": True}),
        ("rotated-page", "ean13", "vector", {"rotate_page": True}),
        ("spot", "ean13", "vector", {"color": "spot"}),
        ("rich-black", "ean13", "vector", {"color": "rich"}),
        ("short-quiet-zone", "ean13", "vector", {"quiet": "short"}),
        ("asymmetric-image", "code128", "raster", {"asymmetric": True}),
        ("tiny", "ean13", "vector", {"tiny": True}),
        ("low-contrast", "code128", "vector", {"color": "light"}),
        ("striped-artwork", "ean13", "stripes", {}),
        ("no-barcode", "ean13", "none", {}),
        ("low-ppi-image", "ean13", "raster", {"factor": 1}),
        ("600-ppi-image", "qrcode", "raster", {"factor": 13}),
    ):
        w, h, pixels = next((d[3], d[4], d[5]) for d in descriptions if d[1] == kind)
        descriptions.append((tag, kind, mode, w, h, pixels, options))
    metadata = []
    for tag, kind, mode, w, h, pixels, options in descriptions:
        scale = 0.2 if options.get("tiny") else min(1.5, 300 / w, 170 / h)
        sx = scale * (1.7 if options.get("asymmetric") else 1)
        sy = scale
        x, y = 40, 35
        factor = options.get("factor", 8) if mode == "raster" else 1
        image_w, image_h, image_pixels = nearest(w, h, pixels, factor) if mode == "raster" else (w, h, pixels)
        metadata.append((tag, kind, next(t for k, t in MASTERS if k == kind)
                         if mode not in ("none", "stripes") else "",
                         x, y, sx*w, sy*h, 72*factor/sx if mode == "raster" else 0,
                         72*factor/sy if mode == "raster" else 0))
        if mode == "none":
            paint = ""
        elif mode == "stripes":
            paint = "0 0 0 1 k\n" + "".join(f"{x+i*6} {y} 3 105 re f\n" for i in range(45))
        elif mode == "vector":
            colors = {"spot": "0.85 scn", "rich": "0.65 0.5 0.5 1 k", "light": "0.65 g"}
            paint = colors.get(options.get("color"), "0 0 0 1 k") + "\n"
            if options.get("color") == "spot":
                paint = "/CSspot cs " + paint
            if options.get("rotate_bars"):
                paint += f"q 0 {sx:.6f} {-sy:.6f} 0 {x+sy*h:.4f} {y} cm\n"
            else:
                paint += f"q {sx:.6f} 0 0 {sy:.6f} {x} {y} cm\n"
            for row in range(h):
                # Rectangles are emitted for each maximal horizontal run, not
                # every pixel. This deliberately keeps the bars vector.
                col = 0
                while col < w:
                    if pixels[row*w+col] >= 128:
                        col += 1
                        continue
                    end = col + 1
                    while end < w and pixels[row*w+end] < 128:
                        end += 1
                    paint += f"{col} {h-1-row} {end-col} 1 re f\n"
                    col = end
            paint += "Q\n"
            if options.get("quiet") == "short":
                first = min(i % w for i, p in enumerate(pixels) if p < 128)
                paint += f"{x + (first-1)*scale:.3f} {y} {scale:.3f} {h*scale:.2f} re f\n"
        else:
            # PDF Image XObjects paint a UNIT square. Multiply by the master
            # dimensions to preserve the intended physical size in points.
            paint = f"q {sx*w:.6f} 0 0 {sy*h:.6f} {x} {y} cm /Barcode Do Q\n"
        image = 0
        if mode == "raster":
            image = pdf.stream(
                f"<< /Type /XObject /Subtype /Image /Width {image_w} /Height {image_h}"
                " /ColorSpace /DeviceGray /BitsPerComponent 8", image_pixels)
        content = pdf.stream("<<", paint.encode("ascii"))
        resources = (f"/XObject << /Barcode {image} 0 R >> " if image else "")
        if options.get("color") == "spot":
            resources += "/ColorSpace << /CSspot [ /Separation /BarcodeSpot /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0 0 1] /N 1 >> ] >> "
        rotate = "/Rotate 90" if options.get("rotate_page") else ""
        page_ids.append(pdf.add(f"<< /Type /Page /Parent {pages} 0 R /MediaBox [0 0 400 250] "
                                f"{rotate} /Resources << {resources}>> /Contents {content} 0 R >>"))
    pdf.objects[pages-1] = (f"<< /Type /Pages /Kids [{' '.join(f'{n} 0 R' for n in page_ids)}] "
                            f"/Count {len(page_ids)} >>").encode()
    catalog = pdf.add(f"<< /Type /Catalog /Pages {pages} 0 R >>")
    pdf.write(catalog)
    (OUT.parent / "phase5_barcodes_expected.txt").write_text(
        "\n".join(expected_line(i, row, metadata[i - 1]) for i, row in enumerate(descriptions, 1)) + "\n",
        encoding="utf-8")
    (OUT.parent / "phase5_barcodes_placement.csv").write_text(
        "page,tag,symbology,text,x_pt,y_bottom_pt,width_pt,height_pt,ppi_x,ppi_y\n"
        + "".join(f'{i},"{tag}",{kind},{text},{x},{y},{width:.4f},{height:.4f},{ppi_x:.2f},{ppi_y:.2f}\n'
                  for i, (tag, kind, text, x, y, width, height, ppi_x, ppi_y) in enumerate(metadata, 1)),
        encoding="utf-8")
    print(f"{OUT}: {len(page_ids)} pages")


if __name__ == "__main__":
    main()
