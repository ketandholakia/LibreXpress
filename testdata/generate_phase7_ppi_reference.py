"""Phase 7 image-inspection numerical reference corpus (promoted from the Phase 7.0 spike).

Stdlib only: `python -I testdata/generate_phase7_ppi_reference.py [--out DIR]` (default DIR = testdata/).
Writes testdata/phase7_ppi_reference.csv deterministically (seeded RNG, fixed case list).

Inputs are float32-rounded matrices (MuPDF's fz_matrix is float) and integer pixel sizes, written as
shortest round-trip decimal of the exact double, so the C++ side reads them bit-exactly.
Reference values use `decimal` with 120 digits and are independent of the C++ implementation:
  J = [[a/w, c/h], [b/w, d/h]]   (points per pixel)
  sigma1 = sqrt of the larger eigenvalue of J^T J (exact quadratic, 120 digits)
  sigma2 = |det J| / sigma1, det from the exact float products
  ppiU = 72 w / |U|, ppiV = 72 h / |V|, ppiMin = 72 / sigma1, ppiMax = 72 / sigma2
Outputs are the correctly rounded nearest doubles; an empty field means "no finite value".
The class column uses the thresholds of plan section 5.5 on the reference ratio sigma2/sigma1:
Collapsed < 1e-9, NearSingular < 1e-4, else Normal; Invalid for non-finite input or w, h <= 0.
"""
import csv
import math
import random
import struct
from decimal import Decimal, getcontext
from pathlib import Path

getcontext().prec = 120
OUT = Path(__file__).resolve().parent / "phase7_ppi_reference.csv"
NEAR, COLLAPSED = Decimal("1e-4"), Decimal("1e-9")


def f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


def D(x):
    return Decimal(x)  # exact conversion of the binary double


def reference(m, w, h):
    if any(not math.isfinite(v) for v in m[:4]) or w <= 0 or h <= 0:
        return "Invalid", None
    a, b, c, d = (D(v) for v in m[:4])
    W, H = Decimal(w), Decimal(h)
    ulen = (a * a + b * b).sqrt()
    vlen = (c * c + d * d).sqrt()
    p, r, q, s = a / W, b / W, c / H, d / H
    tr = p * p + q * q + r * r + s * s
    det = (a * d - b * c) / (W * H)  # exact: float products fit in 120 digits
    disc = tr * tr - 4 * det * det
    disc = disc if disc > 0 else Decimal(0)
    s1 = ((tr + disc.sqrt()) / 2).sqrt()
    if s1 == 0:
        return "Invalid", None
    s2 = abs(det) / s1
    ratio = s2 / s1
    cls = "Collapsed" if ratio < COLLAPSED else "NearSingular" if ratio < NEAR else "Normal"
    out = {
        "ppiU": Decimal(72) * W / ulen if ulen else None,
        "ppiV": Decimal(72) * H / vlen if vlen else None,
        "ppiMin": Decimal(72) / s1,
        "ppiMax": Decimal(72) / s2 if s2 else None,
        "ratio": ratio,
    }
    return cls, out


CASES = []


def add(cat, m, w, h):
    CASES.append((cat, tuple(f32(v) for v in m), w, h))


def rot(t, sx, sy):
    return (sx * math.cos(t), sx * math.sin(t), -sy * math.sin(t), sy * math.cos(t))


# --- named categories ---------------------------------------------------------------------
for s in (0.01, 0.5, 1, 7.2, 72, 1000, 1e5):
    add("uniform", (s, 0, 0, s, 0, 0), 300, 300)
for sx, sy in ((72, 36), (36, 72), (1000, 1), (1, 1000), (123.456, 78.9)):
    add("non-uniform", (sx, 0, 0, sy, 0, 0), 640, 480)
for deg in (0, 1, 15, 30, 45, 60, 89.999, 90, 135, 180, 270, 359.5):
    add("rotation", rot(math.radians(deg), 100, 60) + (0, 0), 1000, 600)
for m in ((-100, 0, 0, 100), (100, 0, 0, -100), (-100, 0, 0, -100), rot(0.7, -80, 50), rot(0.7, 80, -50)):
    add("reflection", m + (0, 0), 400, 300)
for k in (0.1, 0.5, 1, 2, 5, 20, 100):
    add("shear", (100, 0, 100 * k, 50, 0, 0), 500, 250)
    add("shear", (100, 0, 0, 50, 0, 0) if k == 0 else (100, 100 * k, 0, 50, 0, 0), 500, 250)
for t in (0.3, 1.1, 2.5):
    for sx, sy, k in ((100, 30, 0.4), (30, 100, 3), (1, 1, 10)):
        r = rot(t, sx, sy)
        add("combined", (r[0] + k * r[2], r[1] + k * r[3], r[2], r[3], 0, 0), 777, 333)
# singular / collapsed (exactly or nearly linearly dependent columns)
add("singular-exact", (100, 0, 50, 0, 0, 0), 300, 300)
add("singular-exact", (100, 100, 50, 50, 0, 0), 300, 300)
add("singular-exact", (3, 4, 6, 8, 0, 0), 300, 300)
add("singular-exact", (0, 0, 0, 0, 0, 0), 300, 300)
add("singular-exact", (100, 0, 0, 0, 0, 0), 300, 300)
add("singular-exact", (0, 0, 0, 100, 0, 0), 300, 300)
for k in range(2, 16):
    eps = 10.0 ** (-k)
    add("near-singular", (1, 0, 1, eps, 0, 0), 100, 100)          # columns almost parallel
    add("near-singular", (100, 0, 0, 100 * eps, 0, 0), 100, 100)  # one axis collapses
    r = rot(0.9, 100, 100)
    add("near-singular", (r[0], r[1], r[0] * (1 + eps), r[1] * (1 + eps) + eps, 0, 0), 100, 100)
# magnitude extremes
for e in (-8, -4, 4, 8):
    add("magnitude", (10.0 ** e, 0, 0, 10.0 ** e, 0, 0), 1000, 1000)
# invalid input
add("invalid", (100, 0, 0, 100, 0, 0), 0, 300)
add("invalid", (100, 0, 0, 100, 0, 0), 300, 0)
add("invalid", (100, 0, 0, 100, 0, 0), -5, 300)
add("invalid", (float("nan"), 0, 0, 100, 0, 0), 300, 300)
add("invalid", (100, float("inf"), 0, 100, 0, 0), 300, 300)
add("invalid", (100, 0, 0, -float("inf"), 0, 0), 300, 300)
# seeded random matrices
rng = random.Random(70)
for _ in range(3000):
    sc = 10.0 ** rng.uniform(-1, 3)
    m = tuple(rng.uniform(-1, 1) * sc for _ in range(4)) + (0, 0)
    add("random", m, rng.choice((1, 2, 3, 100, 300, 1024, 4096)), rng.choice((1, 2, 3, 100, 300, 1024, 4096)))
# random near-dependent columns
for _ in range(1000):
    sc = 10.0 ** rng.uniform(-1, 3)
    a, b = rng.uniform(-1, 1) * sc, rng.uniform(-1, 1) * sc
    k = rng.uniform(-3, 3)
    eps = 10.0 ** rng.uniform(-14, -3)
    add("random-near-singular", (a, b, k * a + eps * sc * rng.uniform(-1, 1), k * b + eps * sc * rng.uniform(-1, 1), 0, 0),
        rng.choice((10, 300, 1000)), rng.choice((10, 300, 1000)))



def f32repr(v):
    """Shortest decimal that strtof() reads back to exactly this float32 value."""
    if not math.isfinite(v):
        return repr(v)
    for digits in range(1, 10):
        t = format(v, f".{digits}g")
        if f32(float(t)) == v:
            return t
    raise AssertionError(v)


def out(v):
    return "" if v is None else repr(float(v))


if __name__ == "__main__":
    import sys
    if len(sys.argv) == 3 and sys.argv[1] == "--out":
        OUT = Path(sys.argv[2]).resolve() / OUT.name
    elif len(sys.argv) != 1:
        sys.exit("usage: generate_phase7_ppi_reference.py [--out DIR]")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    with open(OUT, "w", newline="", encoding="utf-8") as fh:
        wr = csv.writer(fh, lineterminator="\n")
        wr.writerow(["category", "a", "b", "c", "d", "w", "h", "class", "ppiU", "ppiV", "ppiMin", "ppiMax"])
        for cat, m, w, h in CASES:
            cls, ref = reference(m, w, h)
            wr.writerow([cat] + [f32repr(v) for v in m[:4]] + [w, h, cls] +
                        ([out(ref["ppiU"]), out(ref["ppiV"]), out(ref["ppiMin"]), out(ref["ppiMax"])]
                         if ref else ["", "", "", ""]))
    print("wrote", OUT, len(CASES), "cases")
