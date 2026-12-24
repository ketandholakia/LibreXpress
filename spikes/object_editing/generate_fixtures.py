"""Deterministic, dependency-free PDF fixtures for the object-editing feasibility gate.

Run from any directory: python spikes/object_editing/generate_fixtures.py OUTDIR
Creates *new* files only, with stable bytes and SHA-256 manifest. Never rewrites
an existing output or the repository's golden reference.
"""
import hashlib
import json
from pathlib import Path
import sys


def pdf(objects):
    out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offsets = [0]
    for i, obj in enumerate(objects, 1):
        offsets.append(len(out))
        out += f"{i} 0 obj\n".encode() + obj + b"\nendobj\n"
    start = len(out)
    out += f"xref\n0 {len(offsets)}\n0000000000 65535 f \n".encode()
    out += b"".join(f"{offset:010} 00000 n \n".encode() for offset in offsets[1:])
    out += f"trailer\n<< /Size {len(offsets)} /Root 1 0 R >>\nstartxref\n{start}\n%%EOF\n".encode()
    return bytes(out)


def stream(data, extra=b""):
    return b"<< /Length " + str(len(data)).encode() + b" " + extra + b">>\nstream\n" + data + b"\nendstream"


def fixture(contents, form=None):
    # 1 Catalog; 2 Pages; 3 Page; 4 Contents; 5 optional Form; 6 optional font.
    resources = b"<< /Font << /F1 6 0 R >>"
    if form is not None:
        resources += b" /XObject << /Fm 5 0 R >>"
    resources += b" >>"
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 240 240] /Resources " + resources + b" /Contents 4 0 R >>",
        stream(contents),
        stream(form, b"/Type /XObject /Subtype /Form /BBox [0 0 60 60] /Resources << >> ") if form is not None else b"null",
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
    ]
    return pdf(objects)


CASES = {
    "path_fill_stroke": fixture(
        b"q\n0 1 0 0 k\n20 20 40 40 re f\n"
        b"0 1 0 0 K\n80 20 40 40 re S\n"
        b"0 1 0 0 k 0 1 0 0 K\n140 20 40 40 re B\nQ\n"
    ),
    "text_shows": fixture(
        b"BT /F1 16 Tf 20 160 Td 0 0 0 1 k (AB) Tj [(C) 120 (D)] TJ ET\n"
    ),
    "same_form_twice": fixture(
        b"q 1 0 0 1 20 30 cm /Fm Do Q\n"
        b"q 1 0 0 1 120 30 cm /Fm Do Q\n",
        b"0 0 0 1 k 0 0 45 40 re f\n",
    ),
    "same_colour_overlap": fixture(
        b"0 0 0 1 k\n20 20 60 60 re f\n30 30 60 60 re f\n"
    ),
}


def main():
    root = Path(sys.argv[1]).resolve()
    if root.exists() and any(root.iterdir()):
        raise SystemExit(f"Refusing to overwrite nonempty output directory: {root}")
    root.mkdir(parents=True, exist_ok=True)
    hashes = {}
    for name, data in sorted(CASES.items()):
        target = root / (name + ".pdf")
        with target.open("xb") as f:
            f.write(data)
        hashes[target.name] = hashlib.sha256(data).hexdigest()
    with (root / "sha256.json").open("x", encoding="utf-8") as f:
        json.dump(hashes, f, sort_keys=True, indent=2)
        f.write("\n")
    print(json.dumps(hashes, sort_keys=True, indent=2))


if __name__ == "__main__":
    main()
