"""Reproducible fixtures for merging one ink into another (docs/prepress/INK_MERGE_SPEC.md); stdlib only.

Writes testdata/ink_merge/*.pdf. The expected results are in core/tests/ink_merge_test.cpp.
Run: python testdata/generate_ink_merge.py
"""
from itertools import product
from pathlib import Path

OUT = Path(__file__).resolve().parent / "ink_merge"

RED, PMS, BLUE, GOLD = "Brand Red", "PANTONE 485 C", "Brand Blue", "Gold"
CMYK = {
    RED: (0, .9, .7, .1),
    PMS: (0, 1, .9, 0),
    BLUE: (1, .6, 0, 0),
    GOLD: (0, .2, .8, .1),
    "brand red": (.5, 0, .5, 0),
}


def name(text):
    return "/" + text.replace(" ", "#20")


def numbers(values):
    return " ".join(f"{v:g}" for v in values)


class Pdf:
    """Object 1 is the page tree; the catalog is written last."""

    def __init__(self):
        self.objects = [b""]
        self.pages = []
        self.root_extra = ""

    def add(self, body):
        self.objects.append(body.encode("latin1") if isinstance(body, str) else body)
        return f"{len(self.objects)} 0 R"

    def stream(self, data, extra=""):
        data = data.encode("latin1") if isinstance(data, str) else data
        return self.add(f"<< {extra} /Length {len(data)} >>\nstream\n".encode("latin1") + data + b"\nendstream")

    def spot(self, ink, colour=None):
        """A Separation space of its own, with its own function object."""
        c1 = numbers(colour or CMYK.get(ink, (0, 0, 0, 1)))
        function = self.add(f"<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [{c1}] /N 1 >>")
        return self.add(f"[/Separation {name(ink)} /DeviceCMYK {function}]")

    def mix(self, inks, attributes=None, alternate="/DeviceCMYK"):
        """A DeviceN space. The transform multiplies the inks, sampled at 0 and 1; the first ink varies fastest."""
        samples = bytearray()
        for corner in product((0, 1), repeat=len(inks)):
            tints = corner[::-1]
            for channel in range(4):
                paper = 1.0
                for ink, tint in zip(inks, tints):
                    paper *= 1 - tint * CMYK.get(ink, (0, 0, 0, 1))[channel]
                samples.append(round((1 - paper) * 255))
        if alternate == "/DeviceRGB":
            samples = bytearray(v for i, v in enumerate(samples) if i % 4 != 3)
        outputs = 3 if alternate == "/DeviceRGB" else 4
        function = self.stream(bytes(samples),
                               f"/FunctionType 0 /Domain [{'0 1 ' * len(inks)}] /Range [{'0 1 ' * outputs}] "
                               f"/Size [{'2 ' * len(inks)}] /BitsPerSample 8")
        if attributes is None:
            attributes = self.colorants(inks)
        return self.add(f"[/DeviceN [{' '.join(name(i) for i in inks)}] {alternate} {function} {attributes}]")

    def colorants(self, inks, extra=""):
        entries = " ".join(f"{name(i)} {self.spot(i)}" for i in inks)
        return f"<< /Colorants << {entries} >> {extra} >>"

    def page(self, content, resources="", extra=""):
        body = self.stream(content)
        page = self.add(f"<< /Type /Page /Parent 1 0 R /MediaBox [0 0 200 200] /Contents {body} "
                        f"/Resources << {resources} >> {extra} >>")
        self.pages.append(page)

    def form(self, content, resources=None, extra=""):
        own = "" if resources is None else f"/Resources << {resources} >>"
        return self.stream(content, f"/Type /XObject /Subtype /Form /BBox [0 0 200 200] {own} {extra}")

    def write(self, filename):
        self.objects[0] = f"<< /Type /Pages /Kids [{' '.join(self.pages)}] /Count {len(self.pages)} >>".encode()
        root = self.add(f"<< /Type /Catalog /Pages 1 0 R {self.root_extra} >>")
        out = bytearray(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
        offsets = []
        for index, body in enumerate(self.objects, 1):
            offsets.append(len(out))
            out += f"{index} 0 obj\n".encode() + body + b"\nendobj\n"
        xref = len(out)
        out += f"xref\n0 {len(offsets) + 1}\n0000000000 65535 f \n".encode()
        for offset in offsets:
            out += f"{offset:010d} 00000 n \n".encode()
        out += f"trailer\n<< /Size {len(offsets) + 1} /Root {root} >>\nstartxref\n{xref}\n%%EOF\n".encode()
        (OUT / filename).write_bytes(out)


def spaces(**entries):
    return "/ColorSpace << " + " ".join(f"/{key} {value}" for key, value in entries.items()) + " >>"


OVERPRINT = "/ExtGState << /Op << /OP true /op true /OPM 1 >> /Mul << /BM /Multiply >> /Half << /ca 0.5 /CA 0.5 >> >>"


def plain():
    """Two spots with different definitions, tints 0, 0.4 and 1, and artwork in other inks."""
    pdf = Pdf()
    pdf.page("/R cs 0 scn 10 10 20 20 re f .4 scn 40 10 20 20 re f 1 scn 70 10 20 20 re f\n"
             "/P cs .6 scn 100 10 20 20 re f\n"
             "/B cs .3 scn 130 10 20 20 re f\n"
             ".1 .2 .3 .4 k 160 10 20 20 re f",
             spaces(R=pdf.spot(RED), P=pdf.spot(PMS), B=pdf.spot(BLUE)))
    pdf.write("plain.pdf")


def artwork():
    """Fill, stroke, text, Forms, graphics state and a second page, with the same ink defined in several objects."""
    pdf = Pdf()
    inner = pdf.form("/R cs .3 scn 10 100 20 20 re f", spaces(R=pdf.spot(RED)))
    outer = pdf.form("/R CS .7 SCN 4 w 50 110 m 90 110 l S /In Do",
                     spaces(R=pdf.spot(RED)) + f" /XObject << /In {inner} >>")
    shared = pdf.form("/R cs .8 scn 110 100 20 20 re f")  # takes its colour spaces from the page
    font = "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>"
    resources = (spaces(R=pdf.spot(RED), P=pdf.spot(PMS), B=pdf.spot(BLUE)) +
                 f" /XObject << /Out {outer} /Sh {shared} >> {OVERPRINT} {font}")
    pdf.page("/R cs .5 scn 10 10 20 20 re f\n"
             "/R CS .6 SCN 5 w 40 20 m 70 20 l S\n"
             "/R cs /B CS .9 scn .2 SCN 2 w 80 10 20 20 re B\n"
             "BT /F 18 Tf /R cs 1 scn 10 50 Td (Merge) Tj ET\n"
             "q /Op gs /R cs .4 scn 110 10 20 20 re f Q\n"
             "q /Mul gs /R cs .4 scn 140 10 20 20 re f Q\n"
             "q /Half gs /R cs 1 scn 170 10 20 20 re f Q\n"
             "/Out Do /Sh Do", resources, "/Rotate 90 /TrimBox [5 5 195 195] /BleedBox [2 2 198 198]")
    pdf.page("/P cs .5 scn 10 10 20 20 re f /R cs .25 scn 40 10 20 20 re f /Sh Do", resources)
    pdf.page("0 0 0 1 k 10 10 20 20 re f")
    pdf.write("artwork.pdf")


def names():
    """Names that differ only in case; three inks for chains and several targets."""
    pdf = Pdf()
    pdf.page("/R cs .5 scn 10 10 20 20 re f /L cs .5 scn 40 10 20 20 re f /P cs .5 scn 70 10 20 20 re f",
             spaces(R=pdf.spot(RED), L=pdf.spot("brand red"), P=pdf.spot(PMS)))
    pdf.write("case.pdf")

    pdf = Pdf()
    pdf.page("/R cs .5 scn 10 10 20 20 re f /C cs .5 scn 40 10 20 20 re f /A cs 1 scn 70 10 20 20 re f "
             "/P cs .5 scn 100 10 20 20 re f",
             spaces(R=pdf.spot(RED), C="[/Separation /Cyan /DeviceCMYK "
                    "<< /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [1 0 0 0] /N 1 >>]",
                    A=pdf.spot("All", (1, 1, 1, 1)), P=pdf.spot(PMS)))
    pdf.write("special_names.pdf")

    pdf = Pdf()
    pdf.page("/R cs .5 scn 10 10 20 20 re f /A cs .5 scn 70 10 20 20 re f /P cs .5 scn 100 10 20 20 re f",
             spaces(R=pdf.spot(RED), A=pdf.spot("All", (1, 1, 1, 1)), P=pdf.spot(PMS)))
    pdf.write("tinted_registration.pdf")

    pdf = Pdf()
    pdf.page("/R cs .5 scn 10 10 20 20 re f /S cs .5 scn 40 10 20 20 re f /P cs .5 scn 70 10 20 20 re f",
             spaces(R=pdf.spot(RED), S=pdf.spot(RED, (1, 0, 0, 0)), P=pdf.spot(PMS)))
    pdf.write("two_definitions.pdf")


def overlaps():
    """Specification section 6, one file for each row. The overlap is x 60-100, y 60-100."""
    red = "/R cs {} scn 20 60 80 40 re f"
    under = "/P cs {} scn 60 20 80 80 re f"
    rows = {
        "apart": "/P cs .3 scn 110 20 30 30 re f " + red.format(.5),
        "knockout": under.format(.3) + " " + red.format(.5),
        "multiply": under.format(.3) + " /Mul gs " + red.format(.5),
        "solid_overprint": under.format(.3) + " /Op gs " + red.format(1),
        "half_overprint": under.format(.3) + " /Op gs " + red.format(.5),
        "opacity": under.format(1) + " /Half gs " + red.format(1),
    }
    for row, content in rows.items():
        pdf = Pdf()
        pdf.page("0 0 0 .1 k 0 0 200 200 re f " + content if row == "knockout" else content,
                 spaces(R=pdf.spot(RED), P=pdf.spot(PMS)) + " " + OVERPRINT)
        pdf.write(f"overlap_{row}.pdf")

    # A mixed colour at 0 % source: on its own plate that prints nothing, on the target plate it would clear the ink.
    pdf = Pdf()
    pdf.page("/P cs .3 scn 60 20 80 80 re f /Op gs /M cs 0 .5 scn 20 60 80 40 re f",
             spaces(M=pdf.mix([RED, BLUE]), P=pdf.spot(PMS)) + " " + OVERPRINT)
    pdf.write("overlap_zero_mix.pdf")

    # Neighbours whose shared edge crosses pixels at an angle and at a fraction of a pixel.
    pdf = Pdf()
    pdf.page("/R cs .5 scn 10.13 10.37 m 90.21 23.71 l 80.77 91.43 l 10.13 80.19 l f\n"
             "/P cs .3 scn 90.21 23.71 m 170.3 10.9 l 160.7 95.1 l 80.77 91.43 l f\n"
             "/R cs 1 scn 100 150 m 100 180 l 140 180 l 140 150 l f /P cs 1 scn 140 150 30.5 30 re f",
             spaces(R=pdf.spot(RED), P=pdf.spot(PMS)))
    pdf.write("shared_edge.pdf")


def unsupported():
    """Artwork of a kind that stages 1 and 2 refuse, one file for each kind."""
    ramp = "<< /FunctionType 2 /Domain [0 1] /C0 [0] /C1 [1] /N 1 >>"

    def one(filename, ink, build):
        pdf = Pdf()
        ink_space = pdf.spot(ink)
        content, extra, page_extra = build(pdf, ink_space)
        pdf.page("0 0 0 1 k 10 10 20 20 re f")
        pdf.page("/R cs .5 scn 10 10 20 20 re f /P cs .5 scn 40 10 20 20 re f " + content,
                 spaces(R=pdf.spot(RED), P=pdf.spot(PMS), B=pdf.spot(BLUE)) + " " + extra, page_extra)
        pdf.write(filename)

    def gradient(pdf, space):
        return ("q 10 50 40 40 re W n /Ax sh Q", "/Shading << /Ax << /ShadingType 2 /ColorSpace "
                f"{space} /Coords [10 50 50 50] /Function {ramp} >> >>", "")

    def gradient_pattern(pdf, space):
        pattern = pdf.add(f"<< /Type /Pattern /PatternType 2 /Shading << /ShadingType 2 /ColorSpace {space} "
                          f"/Coords [10 50 50 50] /Function {ramp} >> >>")
        return "/Pattern cs /G scn 10 50 40 40 re f", f"/Pattern << /G {pattern} >>", ""

    def image(pdf, space):
        picture = pdf.stream(b"\x80", "/Type /XObject /Subtype /Image /Width 1 /Height 1 /BitsPerComponent 8 "
                             f"/ColorSpace {space}")
        return "q 40 0 0 40 10 50 cm /Im Do Q", f"/XObject << /Im {picture} >>", ""

    def pattern(pdf, space):
        tile = pdf.stream("/K cs .5 scn 0 0 5 5 re f", "/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 "
                          f"/BBox [0 0 10 10] /XStep 10 /YStep 10 /Resources << {spaces(K=space)} >>")
        return "/Pattern cs /T scn 10 50 40 40 re f", f"/Pattern << /T {tile} >>", ""

    def type3(pdf, space):
        glyph = pdf.stream("1000 0 d0 /K cs .5 scn 0 0 800 800 re f")
        font = pdf.add("<< /Type /Font /Subtype /Type3 /FontBBox [0 0 1000 1000] /FontMatrix [.001 0 0 .001 0 0] "
                       f"/CharProcs << /a {glyph} >> /Encoding << /Type /Encoding /Differences [97 /a] >> "
                       f"/FirstChar 97 /LastChar 97 /Widths [1000] /Resources << {spaces(K=space)} >> >>")
        return "BT /T3 30 Tf 10 50 Td (a) Tj ET", f"/Font << /T3 {font} >>", ""

    def soft_mask(pdf, space):
        group = pdf.form("/K cs .5 scn 0 0 200 200 re f", spaces(K=space),
                         "/Group << /S /Transparency /CS /DeviceCMYK >>")
        return ("q /Sm gs 0 0 0 1 k 10 50 40 40 re f Q",
                f"/ExtGState << /Sm << /SMask << /S /Luminosity /G {group} >> >> >>", "")

    def annotation(pdf, space):
        look = pdf.stream("/K cs 1 scn 0 0 40 40 re f", "/Type /XObject /Subtype /Form /BBox [0 0 40 40] "
                          f"/Resources << {spaces(K=space)} >>")
        return "", "", (f"/Annots [<< /Type /Annot /Subtype /Stamp /Rect [10 50 50 90] /F 4 /AP << /N {look} >> >>]")

    kinds = {"gradient": gradient, "gradient_pattern": gradient_pattern, "image": image, "pattern": pattern,
             "type3": type3, "soft_mask": soft_mask, "annotation": annotation}
    for kind, build in kinds.items():
        one(f"source_in_{kind}.pdf", RED, build)
        if kind != "soft_mask":  # one file is enough to show that a mask in another ink is no obstacle
            one(f"other_in_{kind}.pdf", BLUE, build)

    pdf = Pdf()
    base = pdf.spot(RED)
    pdf.page("/I cs 1 sc 10 10 20 20 re f /P cs .5 scn 40 10 20 20 re f\n"
             "q 20 0 0 20 70 10 cm BI /W 1 /H 1 /BPC 8 /CS /R ID \x80 EI Q",
             spaces(R=base, I=f"[/Indexed {base} 1 <0080>]", P=pdf.spot(PMS)))
    pdf.write("source_in_indexed.pdf")

    pdf = Pdf()
    pdf.page("/R cs .5 scn 10 10 20 20 re f /P cs .5 scn 40 10 20 20 re f",
             spaces(R=pdf.spot(RED), P=pdf.spot(PMS)) + " /ExtGState << /H << /HT << /Type /Halftone /HalftoneType 5 "
             "/Default << /HalftoneType 1 /Frequency 60 /Angle 45 /SpotFunction /Round >> /Brand#20Red "
             "<< /HalftoneType 1 /Frequency 60 /Angle 15 /SpotFunction /Round >> >> >> >>")
    pdf.write("source_halftone.pdf")


def unused_and_untinted():
    pdf = Pdf()
    pdf.page("/P cs .5 scn 10 10 20 20 re f", spaces(R=pdf.spot(RED), M=pdf.mix([RED, BLUE]), P=pdf.spot(PMS)))
    pdf.write("unused.pdf")

    # Selecting a space without a tint means full tint for every ink.
    pdf = Pdf()
    pdf.page("/R cs 10 10 20 20 re f /R CS 4 w 40 20 m 70 20 l S /M cs 80 10 20 20 re f\n"
             "/N cs 110 10 20 20 re f /P cs .5 scn 140 10 20 20 re f",
             spaces(R=pdf.spot(RED), P=pdf.spot(PMS), M=pdf.mix([RED, BLUE]), N=pdf.mix([RED, PMS, BLUE])))
    pdf.write("no_tint.pdf")


# Specification section 5.3: source, second source or None, target.
TABLE = [(.4, None, 0), (.25, None, .25), (.5, None, .3), (.8, None, .6), (1, None, .2), (.5, .5, .5)]


def mixes():
    pdf = Pdf()
    pdf.page("/M cs .5 .25 scn 10 10 20 20 re f /M CS 1 .5 SCN 4 w 40 20 m 70 20 l S /P cs .5 scn 80 10 20 20 re f",
             spaces(M=pdf.mix([RED, BLUE]), P=pdf.spot(PMS)))
    pdf.write("mix_source_only.pdf")

    # Every row of the table, once with a third ink so that the mix stays a mix, and once reduced to one ink.
    pdf = Pdf()
    content = []
    for row, (source, second, target) in enumerate(TABLE):
        for column, extra in enumerate((" .25", "")):
            tints = [source] + ([second] if second is not None else []) + [target]
            space = ("T" if second is not None else "D") + ("b" if extra else "")
            content.append(f"/{space} cs {numbers(tints)}{extra} scn {10 + 40 * column} {10 + 30 * row} 20 20 re f")
    pdf.page("\n".join(content), spaces(
        D=pdf.mix([RED, PMS]), Db=pdf.mix([RED, PMS, BLUE]), T=pdf.mix([RED, GOLD, PMS]),
        Tb=pdf.mix([RED, GOLD, PMS, BLUE]), P=pdf.spot(PMS)))
    pdf.write("mix_table.pdf")

    # The target listed first, between and last: the result always goes to the target's position.
    pdf = Pdf()
    pdf.page("/A cs .5 .25 .3 scn 10 10 20 20 re f /B cs .3 .25 .5 scn 40 10 20 20 re f\n"
             "/C cs .5 .3 .25 .2 scn 70 10 20 20 re f /D cs .2 .5 .25 scn 100 10 20 20 re f",
             spaces(A=pdf.mix([RED, BLUE, PMS]), B=pdf.mix([PMS, BLUE, RED]), C=pdf.mix([RED, PMS, BLUE, GOLD]),
                    D=pdf.mix([GOLD, RED, BLUE]), P=pdf.spot(PMS)))
    pdf.write("mix_positions.pdf")

    # q/Q, device colours and a Form that chooses its own space, in a stream that has to be rewritten.
    pdf = Pdf()
    mix = pdf.mix([RED, PMS, BLUE])
    form = pdf.form("/M cs .5 .3 .1 scn 10 100 20 20 re f", spaces(M=mix))
    pdf.page("/M cs .5 .3 .2 scn q /B cs .4 scn 10 10 20 20 re f q 0 0 0 1 k 40 10 20 20 re f Q 70 10 20 20 re f Q\n"
             "100 10 20 20 re f .25 .25 0 scn 130 10 20 20 re f\n"

             "BT /F 12 Tf 10 50 Td [(Kern) -20 (ed)] TJ ET /Fm Do",
             spaces(M=mix, B=pdf.spot(BLUE), P=pdf.spot(PMS)) + f" /XObject << /Fm {form} >> "
             "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>")
    pdf.write("mix_state.pdf")


def attributes():
    hints = ("/Subtype /NChannel /MixingHints << /Solidities << /Brand#20Red .5 /Brand#20Blue .6 >> "
             "/PrintingOrder [/Brand#20Red /Brand#20Blue] /DotGain << /Brand#20Red "
             "<< /FunctionType 2 /Domain [0 1] /N 1 >> >> >>")
    pdf = Pdf()
    pdf.page("/M cs .5 .25 scn 10 10 20 20 re f /K cs .5 scn 40 10 20 20 re f",
             spaces(M=pdf.mix([RED, BLUE], pdf.colorants([RED, BLUE], hints)),
                    K=pdf.mix([BLUE], pdf.colorants([RED, BLUE])), P=pdf.spot(PMS)))
    pdf.write("nchannel.pdf")

    pdf = Pdf()
    process = "/Subtype /NChannel /Process << /ColorSpace /DeviceCMYK /Components [/Brand#20Red] >>"
    pdf.page("/M cs .5 .25 scn 10 10 20 20 re f",
             spaces(M=pdf.mix([RED, BLUE], pdf.colorants([RED, BLUE], process)), P=pdf.spot(PMS)))
    pdf.write("source_under_process.pdf")

    # The target exists only in a mix, with and without its own definition.
    for filename, listed in (("target_in_colorants.pdf", [PMS, BLUE]), ("target_undefined.pdf", [BLUE])):
        pdf = Pdf()
        pdf.page("/R cs .5 scn 10 10 20 20 re f /M cs .5 .25 scn 40 10 20 20 re f",
                 spaces(R=pdf.spot(RED), M=pdf.mix([PMS, BLUE], pdf.colorants(listed))))
        pdf.write(filename)

    pdf = Pdf()
    pdf.page("/M cs .5 .25 .5 scn 10 10 20 20 re f",
             spaces(M=pdf.mix([RED, PMS, BLUE], alternate="/DeviceRGB"), P=pdf.spot(PMS)))
    pdf.write("mix_rgb.pdf")

    pdf = Pdf()
    many = [RED] + [f"Ink {i}" for i in range(1, 12)]
    pdf.page(f"/M cs {'.1 ' * len(many)}scn 10 10 20 20 re f",
             spaces(M=pdf.mix(many, "<< >>"), P=pdf.spot(PMS)))
    pdf.write("mix_too_many.pdf")


def inherited():
    # The Form sets tints for the space the page selected. Merging would leave it one tint too many.
    pdf = Pdf()
    form = pdf.form(".5 .3 .1 scn 10 100 20 20 re f", "")
    pdf.page("/M cs .5 .3 .2 scn 10 10 20 20 re f /Fm Do",
             spaces(M=pdf.mix([RED, PMS, BLUE]), P=pdf.spot(PMS)) + f" /XObject << /Fm {form} >>")
    pdf.write("form_inherits_tints.pdf")

    # The same Form under a plain spot is harmless: the number of tints does not change.
    pdf = Pdf()
    form = pdf.form("10 100 20 20 re f .3 scn 40 100 20 20 re f", "")
    pdf.page("/R cs .5 scn 10 10 20 20 re f /Fm Do",
             spaces(R=pdf.spot(RED), P=pdf.spot(PMS)) + f" /XObject << /Fm {form} >>")
    pdf.write("form_inherits_plain.pdf")


def main():
    OUT.mkdir(exist_ok=True)
    for make in (plain, artwork, names, overlaps, unsupported, unused_and_untinted, mixes, attributes, inherited):
        make()
    print(f"{len(list(OUT.glob('*.pdf')))} files in {OUT}")


if __name__ == "__main__":
    main()
