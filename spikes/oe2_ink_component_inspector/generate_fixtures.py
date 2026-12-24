"""Independent authored OE-2 component fixtures; no production scanner imports.
Creates new files only. Names and tint arrays below are authored expectations,
not derived by running the extraction code being tested.
"""
import hashlib
import json
from pathlib import Path
import sys


def stream(data, attrs=b""):
    return b"<< /Length " + str(len(data)).encode() + b" " + attrs + b">>\nstream\n" + data + b"\nendstream"


def pdf(objects):
    out = bytearray(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
    offsets = [0]
    for i, obj in enumerate(objects, 1):
        offsets.append(len(out))
        out += f"{i} 0 obj\n".encode() + obj + b"\nendobj\n"
    start = len(out)
    out += f"xref\n0 {len(offsets)}\n0000000000 65535 f \n".encode()
    out += b"".join(f"{o:010} 00000 n \n".encode() for o in offsets[1:])
    out += f"trailer\n<< /Size {len(offsets)} /Root 1 0 R >>\nstartxref\n{start}\n%%EOF\n".encode()
    return bytes(out)


def tint(n, alt=b"0 .2 .4 0"):
    return stream(b"{ " + b"pop " * n + alt + b" }",
                  b"/FunctionType 4 /Domain [" + b"0 1 " * n + b"] /Range [0 1 0 1 0 1 0 1] ")


LONG = "Very long decoded ink name with escaped spaces # slash / and exact Case " + "x" * 160


def name(text):
    return b"/" + b"".join(bytes([c]) if 33 <= c <= 126 and c not in b"#/%()<>[]{}"
                           else f"#{c:02X}".encode() for c in text.encode("utf-8"))


def fixture(content, space=None, n=1, extra=None, alternate=b"0 .2 .4 0"):
    resources = b"<< /Font << /F1 8 0 R >> /ExtGState << /A << /OP true /op false /OPM 0 >> /B << /OP false /op true /OPM 1 >> >>"
    if space is not None:
        resources += b" /ColorSpace << /S 5 0 R /T 9 0 R >>"
    if extra:
        resources += b" " + extra[0]
    resources += b" >>"
    return pdf([
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 240 240] /Resources " + resources + b" /Contents 4 0 R >>",
        stream(content), space or b"null", tint(n), b"null",
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        space or b"null", *(extra[1] if extra else []),
    ])


def rect(op=b"f"):
    return b" 30 40 100 80 re " + op + b"\n"


cases = {}


def add(key, data, components=None, names=None, note=""):
    cases[key] = (data, {"components": components, "names": names, "note": note})


for key, values in [
    ("cmyk_fill", [1, .15, 0, .25]), ("zero_process", [0, 0, 0, 0]),
    ("rich_black", [.6, .4, .4, 1]), ("above_limit", [.9, .9, .9, 1]),
]:
    add(key, fixture((" ".join(map(str, values)) + " k").encode() + rect()), values)
add("cmyk_stroke", fixture(b".1 .2 .3 .4 K 2 w" + rect(b"S")), [.1, .2, .3, .4])
add("combined", fixture(b"1 0 0 0 k 0 1 0 0 K 3 w" + rect(b"B")),
    note="Two independent observations: fill then stroke, never paired.")
for key, ink in [("spot", "PANTONE 300 C"), ("spot_process_cyan", "Cyan"), ("white", "Opaque White"),
                 ("varnish", "Varnish"), ("dieline", "DIE-LINE"),
                 ("long_name", LONG), ("case_name", "cyan"),
                 ("special_all", "All"), ("special_none", "None")]:
    space = b"[/Separation " + name(ink) + b" /DeviceCMYK 6 0 R]"
    content = b""
    for i, value in enumerate([0, .25, 1]):
        content += f"/S cs {value} scn {10+i*70} 40 50 60 re f\n".encode()
    add(key, fixture(content, space), [0, .25, 1], [ink],
        "None may be suppressed by interpreter; no callback means no claimed value.")

for key, inks, values, attrs in [
    ("multi_spot", ["Spot A", "Spot B", "Varnish"], [.2, .6, 0], b""),
    ("process_spot", ["Cyan", "Magenta", "Yellow", "Black", "PANTONE 300 C", "Opaque White", "Varnish", "DIE-LINE"],
     [1, .15, 0, 0, .25, 1, 0, 1], b""),
    ("nchannel", ["Cyan", "Magenta", "Yellow", "Black", "Spot A"], [.1, .2, .3, .4, .5],
     b" << /Subtype /NChannel >>"),
    ("similar_names", ["Spot", "spot", "SPOT"], [0, .5, 1], b""),
]:
    space = b"[/DeviceN [" + b" ".join(map(name, inks)) + b"] /DeviceCMYK 6 0 R" + attrs + b"]"
    add(key, fixture(b"/S cs " + " ".join(map(str, values)).encode() + b" scn" + rect(),
                     space, len(inks)), values, inks)

spot = b"[/Separation /SameName /DeviceCMYK 6 0 R]"
add("equal_selection", fixture(b"/S cs .5 scn 10 20 50 50 re f 80 20 50 50 re f", spot), [.5, .5], ["SameName"])
add("mixed_selection", fixture(b"/S cs .2 scn 10 20 50 50 re f .8 scn 80 20 50 50 re f", spot), [.2, .8], ["SameName"])
add("different_definitions", fixture(b"/S cs .5 scn 10 20 50 50 re f /T cs .5 scn 80 20 50 50 re f", spot),
    note="Distinct loaded definitions may be interned by MuPDF only if actually same runtime identity.")
add("incompatible", fixture(b"1 0 0 0 k 10 20 50 50 re f /S cs .2 scn 80 20 50 50 re f", spot))
add("rgb", fixture(b".2 .4 .6 rg" + rect()), [.2, .4, .6])
add("gray", fixture(b".4 g" + rect()), [.4])
add("lab", fixture(b"/S cs 50 10 -10 scn" + rect(),
                   b"[/Lab << /WhitePoint [.9505 1 1.089] /Range [-128 127 -128 127] >>]"),
    note="Callback space may be interpreter-transformed; no process tint claim.")
add("calrgb", fixture(b"/S cs .2 .3 .4 scn" + rect(), b"[/CalRGB << /WhitePoint [.9505 1 1.089] >>]"))
add("calgray", fixture(b"/S cs .4 scn" + rect(), b"[/CalGray << /WhitePoint [.9505 1 1.089] >>]"))
add("indexed", fixture(b"/S cs 1 scn" + rect(), b"[/Indexed /DeviceRGB 1 <000000FF0000>]"),
    note="Indexed may resolve to base-space callback values; no original index claim unless observed.")
icc = (Path(__file__).resolve().parents[2] / "testdata/icc/artifex_cmyk_swop.icc").read_bytes()
add("icc", fixture(b"/S cs .1 .2 .3 .4 scn" + rect(), b"[/ICCBased 10 0 R]",
                   extra=(b"", [stream(icc, b"/N 4 /Alternate /DeviceCMYK ")])),
    note="Production scanner disables ICC for legacy equivalence: callback may expose substituted DeviceCMYK, not original ICCBased identity.")
add("text", fixture(b"BT /F1 16 Tf 20 100 Td .1 .2 .3 .4 k (Observed ink text) Tj ET"))
add("nested_state", fixture(b".1 .2 .3 .4 k q /B gs q .5 .6 .7 .8 k" + rect() + b"Q Q" + rect()))
add("overprint", fixture(b"/A gs 1 0 0 0 k 0 1 0 0 K 3 w" + rect(b"B") +
                         b"/B gs 1 0 0 0 k 0 1 0 0 K 3 w 140 40 50 80 re B"))
image = stream(bytes([255,0,0]), b"/Type /XObject /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceRGB /BitsPerComponent 8 ")
mask = stream(bytes([128]), b"/Type /XObject /Subtype /Image /Width 1 /Height 1 /ImageMask true /BitsPerComponent 1 ")
add("image", fixture(b"q 100 0 0 80 30 40 cm /I Do Q", extra=(b"/XObject << /I 10 0 R >>", [image])))
add("image_mask", fixture(b"1 0 0 0 k q 100 0 0 80 30 40 cm /I Do Q",
                          extra=(b"/XObject << /I 10 0 R >>", [mask])))
add("shading", fixture(b"/Sh sh", extra=(b"/Shading << /Sh << /ShadingType 2 /ColorSpace /DeviceRGB /Coords [0 0 240 240] /Function << /FunctionType 2 /Domain [0 1] /C0 [0 0 0] /C1 [1 0 0] /N 1 >> /Extend [true true] >> >>", [])))
pattern = stream(b"1 0 0 0 k 0 0 10 10 re f", b"/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 10 10] /XStep 10 /YStep 10 /Resources << >> ")
add("pattern", fixture(b"/Pattern cs /P scn" + rect(),
                       extra=(b"/Pattern << /P 10 0 R >>", [pattern])))
add("bad_devicen_count", fixture(b"/S cs .5 scn" + rect(), b"[/DeviceN [] /DeviceCMYK 6 0 R]"),
    note="Interpreter rejection/repair is expected; never claim source validity from callbacks.")
add("bad_colourspace", fixture(b"/S cs .5 scn" + rect(), b"[/UnknownSpace 0]"),
    note="Rejection/repair or unavailable is correct.")
add("out_of_range_source", fixture(b"2 -1 0 1 k" + rect()),
    note="Interpreter may clamp before callback; report observed values, not lexical operands.")


def main():
    root = Path(sys.argv[1])
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise SystemExit("Refusing to overwrite nonempty fixture directory")
    manifest = {}
    for key, (data, expected) in sorted(cases.items()):
        path = root / (key + ".pdf")
        path.write_bytes(data)
        manifest[path.name] = {"sha256": hashlib.sha256(data).hexdigest(), **expected}
    (root / "expectations.json").write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(f"Created {len(cases)} independently authored fixtures")


if __name__ == "__main__":
    main()
