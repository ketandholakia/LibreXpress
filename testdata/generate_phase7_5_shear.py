#!/usr/bin/env python3
"""Phase 7.5 fixture: a sheared placement that crosses the resolution threshold ONLY under
worst-direction PPI (decision D2), plus boundary and shear-but-clean controls.

One page, ONE 100x100 px RGB image XObject reused three times (also covering "a reused image
positioned at different physical sizes has per-placement outcomes"):

  case              CTM (a b c d)                    ppiU=ppiV        ppiMin            per-axis    D2
  sheared_crossing  23, 0, 23*cos30, 23*sin30        313.043478...    229.189...        no finding  FINDING
  boundary_exact    24, 0, 0, 24                     300 exactly      300 exactly       no finding  no finding
  sheared_clean     17.5, 0, 17.5*cos30, 17.5*sin30  411.428571...    301.194...        no finding  no finding

All expected values are computed analytically here (decimal, 12 digits) — never read from the app.
The production geometry must reproduce them from the CTM alone; MuPDF applies nothing else to
these placements (no /Rotate, no /UserUnit, CropBox at the origin).

Deterministic: stdlib only, fixed zlib level, no timestamps; two runs are byte-identical.
Regenerate:  python -I testdata/generate_phase7_5_shear.py [--out DIR]
Outputs:     phase7_5_shear.pdf, phase7_5_shear_expected.csv (both manifest-pinned).
"""
import argparse
import decimal
import hashlib
import pathlib
import zlib

D = decimal.Decimal
decimal.getcontext().prec = 60

W = H = 100          # image pixels
THRESHOLD = D(300)   # the colour threshold the tests configure

COS30 = D("0.8660254037844386467637231707529361614726085934299")  # sqrt(3)/2
SIN30 = D("0.5")

# sigma1 of [[1, cos30],[0, sin30]] (unit-shear Jacobian): computed from the stable formula.
T = 1 + COS30 ** 2 + SIN30 ** 2          # trace of M^T M
DET = SIN30 ** 2                          # det M = sin30 (unit scale)
S1 = ((T + (T * T - 4 * DET).sqrt()) / 2).sqrt()


def ppi_u(size_pt):
    return D(72) * W / size_pt


def ppi_min(size_pt, sheared):
    return D(72) * W / (size_pt * (S1 if sheared else D(1)))


CASES = [
    ("sheared_crossing", D("23"), True),
    ("boundary_exact", D("24"), False),
    ("sheared_clean", D("17.5"), True),
]


def flate_rgb_pixels():
    # Deterministic gradient; content is irrelevant to the expectations (geometry only).
    rows = bytearray()
    for y in range(H):
        for x in range(W):
            rows += bytes(((x * 255) // W, (y * 255) // H, 128))
    return zlib.compress(bytes(rows), 9)


def build_pdf():
    pixels = flate_rgb_pixels()
    content_parts = []
    for i, (name, size, sheared) in enumerate(CASES):
        if sheared:
            c = size * COS30
            d = size * SIN30
        else:
            c = D(0)
            d = size
        content_parts.append(f"q {size} 0 {c:.12f} {d:.12f} {10 + i * 120} 300 cm /{name} Do Q")
    content = "\n".join(content_parts)

    objs = {}
    objs[1] = b"<< /Type /Catalog /Pages 2 0 R >>"
    objs[2] = b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"
    objs[3] = (f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 700 400] "
               f"/Resources << /XObject << {chr(32).join('/' + n + ' ' + str(4 + i) + ' 0 R' for i, (n, _s, _sh) in enumerate(CASES))} >> >> "
               f"/Contents 7 0 R >>").encode()
    image_dict = (f"<< /Type /XObject /Subtype /Image /Width {W} /Height {H} /ColorSpace /DeviceRGB "
                  f"/BitsPerComponent 8 /Length {len(pixels)} >>\nstream\n").encode() + pixels + b"\nendstream"
    for i, (name, _size, _sheared) in enumerate(CASES):
        objs[4 + i] = image_dict
    objs[7] = (f"<< /Length {len(content)} >>\nstream\n{content}\nendstream").encode()

    out = bytearray(b"%PDF-1.7\n")
    offsets = {}
    for num in sorted(objs):
        offsets[num] = len(out)
        out += f"{num} 0 obj\n".encode() + objs[num] + b"\nendobj\n"
    xref_at = len(out)
    out += f"xref\n0 {len(objs) + 1}\n".encode()
    out += b"0000000000 65535 f \n"
    for num in sorted(objs):
        out += f"{offsets[num]:010d} 00000 n \n".encode()
    out += f"trailer\n<< /Size {len(objs) + 1} /Root 1 0 R >>\nstartxref\n{xref_at}\n%%EOF\n".encode()
    return bytes(out), hashlib.sha256(bytes(out)).hexdigest()


def build_expected_csv():
    lines = ["case,size_pt,ppiU,ppiV,ppiMin,finding_per_axis_300,finding_worstdir_300"]
    for name, size, sheared in CASES:
        u = ppi_u(size)
        m = ppi_min(size, sheared)
        per_axis = "finding" if u < THRESHOLD else "clean"
        worst = "finding" if m < THRESHOLD else "clean"
        lines.append(f"{name},{size.quantize(D('0.000000000001'))},"
                     f"{u.quantize(D('0.000000000001'))},{u.quantize(D('0.000000000001'))},"
                     f"{m.quantize(D('0.000000000001'))},{per_axis},{worst}")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default=str(pathlib.Path(__file__).resolve().parent))
    args = parser.parse_args()
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)

    pdf, sha = build_pdf()
    (out / "phase7_5_shear.pdf").write_bytes(pdf)
    csv = build_expected_csv()
    (out / "phase7_5_shear_expected.csv").write_text(csv, encoding="utf-8", newline="\n")
    print(f"phase7_5_shear.pdf {len(pdf)} bytes sha256 {sha}")
    print(csv)


if __name__ == "__main__":
    main()
