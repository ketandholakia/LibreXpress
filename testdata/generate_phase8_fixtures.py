"""Deterministic fixtures for Phase 8.0 print-export feasibility spikes.

Writes small, hand-assembled PDFs (no timestamps, fixed object order, uncompressed content) into the output directory:

  p8_cmyk_steps.pdf      C/M/Y/K 0..100 % step patches, rich black, RGB and gray patches
  p8_spot.pdf            Separation inks: PANTONE 485 C, PANTONE 300 C, DieCut, White, Varnish (+ overprint over cyan)
  p8_overprint.pdf       overprint vs knockout, K text overprint, spot overprint
  p8_transparency.pdf    constant alpha, multiply blend, luminosity soft mask, isolated group
  p8_gradient_pattern.pdf axial / radial CMYK shadings and a tiling pattern spanning many band boundaries
  p8_image.pdf           interpolated CMYK / RGB images, 1-bit image mask
  p8_geometry.pdf        4 pages: non-zero origin + all page boxes, /Rotate 90, /UserUnit 2, a different page size
  p8_text.pdf            embedded Bitstream Vera subset text (6 pt and 24 pt) plus vector curves (needs reportlab)
  p8_outputintent.pdf    only when --intent-profile PATH is given (embeds the user supplied CMYK profile; not committed)

Usage: python generate_phase8_fixtures.py OUTDIR [--intent-profile cmyk.icc]
"""
import os
import struct
import sys
import zlib


class Pdf:
    def __init__(self):
        self.objs = []  # list of bytes (object body, without "n 0 obj")

    def add(self, body):
        if isinstance(body, str):
            body = body.encode('latin1')
        self.objs.append(body)
        return len(self.objs)

    def stream(self, dict_extra, data, compress=False):
        if isinstance(data, str):
            data = data.encode('latin1')
        if compress:
            data = zlib.compress(data, 9)
            dict_extra += ' /Filter /FlateDecode'
        return self.add(b'<< ' + dict_extra.encode('latin1') + b' /Length ' + str(len(data)).encode() +
                        b' >>\nstream\n' + data + b'\nendstream')

    def reserve(self):
        self.objs.append(None)
        return len(self.objs)

    def set(self, n, body):
        if isinstance(body, str):
            body = body.encode('latin1')
        self.objs[n - 1] = body

    def save(self, path, root):
        out = bytearray(b'%PDF-1.7\n%\xe2\xe3\xcf\xd3\n')
        offs = []
        for i, b in enumerate(self.objs):
            offs.append(len(out))
            out += ('%d 0 obj\n' % (i + 1)).encode() + b + b'\nendobj\n'
        x = len(out)
        out += ('xref\n0 %d\n' % (len(self.objs) + 1)).encode() + b'0000000000 65535 f \n'
        for o in offs:
            out += ('%010d 00000 n \n' % o).encode()
        out += ('trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%d\n%%%%EOF\n' % (len(self.objs) + 1, root, x)).encode()
        with open(path, 'wb') as f:
            f.write(out)


def fn_tint(c1, n=4):
    z = ' '.join(['0'] * n)
    return '<< /FunctionType 2 /Domain [0 1] /C0 [%s] /C1 [%s] /N 1 >>' % (z, ' '.join(str(v) for v in c1))


def sep_cs(name, alt_c1):
    return '[/Separation /%s /DeviceCMYK %s]' % (name.replace(' ', '#20'), fn_tint(alt_c1))


def doc(pdf, pages_kids, extra_root=''):
    pages = pdf.reserve()
    root = pdf.add('<< /Type /Catalog /Pages %d 0 R %s >>' % (pages, extra_root))
    pdf.set(pages, '<< /Type /Pages /Kids [%s] /Count %d >>' % (' '.join('%d 0 R' % k for k in pages_kids), len(pages_kids)))
    return root, pages


def simple_page(pdf, pages_ref_placeholder, content, resources='', boxes='/MediaBox [0 0 595 842]', extra=''):
    c = pdf.stream('', content)
    # parent patched after the pages object is known: we use a forward reference to object #1 (reserved first)
    return pdf.add('<< /Type /Page /Parent %d 0 R %s /Contents %d 0 R /Resources << %s >> %s >>' %
                   (pages_ref_placeholder, boxes, c, resources, extra))


def build(path, make):
    pdf = Pdf()
    pages = pdf.reserve()  # object 1 is always /Pages
    kids = make(pdf, pages)
    root = pdf.add('<< /Type /Catalog /Pages %d 0 R %s >>' % (pages, make.extra_root if hasattr(make, 'extra_root') else ''))
    pdf.set(pages, '<< /Type /Pages /Kids [%s] /Count %d >>' % (' '.join('%d 0 R' % k for k in kids), len(kids)))
    pdf.save(path, root)


def cmyk_steps(pdf, pages):
    c = []
    steps = [0, 0.1, 0.25, 0.5, 0.75, 1.0]
    for i in range(4):
        for k, v in enumerate(steps):
            vals = [0, 0, 0, 0]
            vals[i] = v
            c.append('%g %g %g %g k %d %d 60 60 re f' % (vals[0], vals[1], vals[2], vals[3], 40 + k * 80, 700 - i * 90))
    c.append('1 1 1 1 k 40 280 60 60 re f')          # 400 % rich black
    c.append('0.2 0.4 0.6 rg 140 280 60 60 re f')    # RGB patch
    c.append('0.5 g 240 280 60 60 re f')             # gray 50 %
    c.append('0 0 0 1 k 340 280 60 60 re f')
    c.append('0 0 0 0 k 440 280 60 60 re f')         # explicit white
    return [simple_page(pdf, pages, '\n'.join(c))]


def spot(pdf, pages):
    inks = [('PANTONE 485 C', [0, 0.91, 0.76, 0]), ('PANTONE 300 C', [1, 0.44, 0, 0]), ('DieCut', [0, 1, 1, 0]),
            ('White', [0, 0, 0, 0.1]), ('Varnish', [0, 0, 0, 0.05])]
    res = '/ColorSpace << ' + ' '.join('/CS%d %s' % (i, sep_cs(n, a)) for i, (n, a) in enumerate(inks)) + ' >> ' \
          '/ExtGState << /GSop << /OP true /op true /OPM 1 >> >>'
    c = []
    for i in range(len(inks)):
        c.append('/CS%d cs 1 scn %d 700 60 60 re f' % (i, 40 + i * 100))
        c.append('/CS%d cs 0.5 scn %d 620 60 60 re f' % (i, 40 + i * 100))
    c.append('1 0 0 0 k 40 480 120 80 re f')                         # cyan base
    c.append('/GSop gs /CS0 cs 1 scn 100 500 120 80 re f')           # spot overprinting cyan
    c.append('/CS1 cs 1 scn 300 480 120 80 re f')                    # spot knocking out nothing (on white)
    c.append('0 0 0 1 k 40 300 100 100 re f')
    return [simple_page(pdf, pages, '\n'.join(c), res)]


def overprint(pdf, pages):
    res = ('/ExtGState << /OPon << /OP true /op true /OPM 1 >> /OPoff << /OP false /op false >> >> '
           '/ColorSpace << /CS0 %s >> /Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>' %
           sep_cs('PANTONE 485 C', [0, 0.91, 0.76, 0]))
    c = ['1 0 0 0 k 40 600 140 100 re f', '/OPon gs 0 1 0 0 k 100 640 140 100 re f',        # magenta overprints cyan
         '/OPoff gs 1 0 0 0 k 300 600 140 100 re f', '0 1 0 0 k 360 640 140 100 re f',       # knockout version
         '/OPon gs 0 0 0 1 k BT /F1 40 Tf 40 480 Td (Black text OP) Tj ET',
         '/OPoff gs 1 0 0 0 k 40 300 200 100 re f', '/OPon gs /CS0 cs 1 scn 100 320 200 100 re f',
         '/OPon gs 1 1 1 1 k 320 300 100 100 re f', '/OPon gs 0 0 0 0 k 340 320 60 60 re f']   # white overprint = nothing
    return [simple_page(pdf, pages, '\n'.join(c), res)]


def transparency(pdf, pages):
    # luminosity soft mask: axial gray shading in a transparency group
    mask_form = pdf.stream('/Type /XObject /Subtype /Form /BBox [0 0 595 842] /Group << /S /Transparency /CS /DeviceGray >> '
                           '/Resources << /Shading << /Sh1 << /ShadingType 2 /ColorSpace /DeviceGray /Coords [0 0 300 0] '
                           '/Function << /FunctionType 2 /Domain [0 1] /C0 [0] /C1 [1] /N 1 >> /Extend [true true] >> >> >>',
                           '/Sh1 sh')
    grp = pdf.stream('/Type /XObject /Subtype /Form /BBox [0 0 200 200] /Group << /S /Transparency /I true /CS /DeviceCMYK >> '
                     '/Resources << >>', '1 0 0 0 k 0 0 120 120 re f 0 1 0 0 k 60 60 120 120 re f')
    res = ('/ExtGState << /A50 << /ca 0.5 /CA 0.5 >> /MUL << /BM /Multiply >> '
           '/SM << /SMask << /Type /Mask /S /Luminosity /G %d 0 R >> >> /SM0 << /SMask /None >> >> '
           '/XObject << /G1 %d 0 R >>' % (mask_form, grp))
    c = ['0 0 0 1 k 40 600 300 100 re f', '/A50 gs 0 1 1 0 k 100 560 300 100 re f',
         '/MUL gs 1 0.5 0 0 k 200 640 200 100 re f',
         'q /SM gs 0 1 0 0 k 40 400 300 100 re f Q',
         'q /A50 gs 1 0 0 0 0 1 300 200 cm /G1 Do Q',
         'q 1 0 0 1 40 200 cm /G1 Do Q']
    return [simple_page(pdf, pages, '\n'.join(c), res)]


def gradient_pattern(pdf, pages):
    pat = pdf.stream('/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 20 20] /XStep 20 /YStep 20 '
                     '/Resources << >>', '1 0 0 0 k 0 0 10 10 re f 0 0 1 0 k 10 10 10 10 re f')
    res = ('/Shading << /Ax << /ShadingType 2 /ColorSpace /DeviceCMYK /Coords [40 0 555 0] /Function << /FunctionType 2 '
           '/Domain [0 1] /C0 [1 0 0 0] /C1 [0 0 1 0.3] /N 1 >> /Extend [true true] >> '
           '/Rad << /ShadingType 3 /ColorSpace /DeviceCMYK /Coords [300 400 0 300 400 150] /Function << /FunctionType 2 '
           '/Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >> /Extend [false false] >> >> '
           '/Pattern << /P1 %d 0 R >> /ColorSpace << /PCS [/Pattern] >>' % pat)
    c = ['q 40 700 515 100 re W n /Ax sh Q', 'q 100 250 400 300 re W n /Rad sh Q', '/PCS cs /P1 scn 40 40 515 160 re f',
         '/PCS cs /P1 scn 40 560 515 120 re f']
    return [simple_page(pdf, pages, '\n'.join(c), res)]


def image(pdf, pages):
    cm = bytearray()
    for y in range(32):
        for x in range(32):
            cm += bytes([x * 8, y * 8, (x + y) * 4 & 255, ((x ^ y) * 6) & 255])
    rgb = bytearray()
    for y in range(8):
        for x in range(8):
            rgb += bytes([x * 32, y * 32, 128])
    mask = bytes([0xAA, 0x55] * 4 * 4)  # 8x8... 1-bit 16x8 -> rows of 2 bytes
    im1 = pdf.stream('/Type /XObject /Subtype /Image /Width 32 /Height 32 /ColorSpace /DeviceCMYK /BitsPerComponent 8 /Interpolate true',
                     bytes(cm), True)
    im2 = pdf.stream('/Type /XObject /Subtype /Image /Width 8 /Height 8 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Interpolate true',
                     bytes(rgb), True)
    im3 = pdf.stream('/Type /XObject /Subtype /Image /Width 16 /Height 8 /ImageMask true /BitsPerComponent 1', mask[:16])
    res = '/XObject << /I1 %d 0 R /I2 %d 0 R /I3 %d 0 R >>' % (im1, im2, im3)
    c = ['q 400 0 0 300 40 500 cm /I1 Do Q', 'q 300 0 0 300 40 150 cm /I2 Do Q',
         'q 0 0 0 1 k 160 0 0 80 400 150 cm /I3 Do Q']
    return [simple_page(pdf, pages, '\n'.join(c), res)]


def corners(w, h, x0=0, y0=0, s=20):
    # unrotated user-space corner markers: BL cyan, BR magenta, TL yellow, TR black
    return ['1 0 0 0 k %g %g %g %g re f' % (x0, y0, s, s), '0 1 0 0 k %g %g %g %g re f' % (x0 + w - s, y0, s, s),
            '0 0 1 0 k %g %g %g %g re f' % (x0, y0 + h - s, s, s), '0 0 0 1 k %g %g %g %g re f' % (x0 + w - s, y0 + h - s, s, s)]


def geometry(pdf, pages):
    kids = []
    # page 1: non-zero origin, all boxes, art outside CropBox
    c = ['0.1 0.1 0 0 k 100 200 400 500 re f',                       # full MediaBox tint
         '0 0 0 1 K 1 w 140 240 320 420 re S',                        # trim outline
         '0 0.6 1 0 k 125 225 12 12 re f',                            # in bleed, outside trim, inside crop
         '0 1 1 0 k 102 202 15 15 re f']                              # outside CropBox but inside MediaBox
    c += corners(320, 420, 140, 240, 15)
    kids.append(simple_page(pdf, pages, '\n'.join(c),
                            boxes='/MediaBox [100 200 500 700] /CropBox [120 220 480 680] /TrimBox [140 240 460 660] '
                                  '/BleedBox [130 230 470 670] /ArtBox [160 260 440 640]'))
    # page 2: rotated
    kids.append(simple_page(pdf, pages, '\n'.join(corners(300, 500)), boxes='/MediaBox [0 0 300 500]', extra='/Rotate 90'))
    # page 3: UserUnit 2
    kids.append(simple_page(pdf, pages, '\n'.join(corners(200, 300)), boxes='/MediaBox [0 0 200 300]', extra='/UserUnit 2.0'))
    # page 4: Letter
    kids.append(simple_page(pdf, pages, '\n'.join(corners(612, 792)), boxes='/MediaBox [0 0 612 792]'))
    return kids


def text_fixture(path):
    try:
        from reportlab.pdfgen import canvas
        from reportlab.pdfbase import pdfmetrics
        from reportlab.pdfbase.ttfonts import TTFont
        import reportlab
    except Exception as e:  # pragma: no cover
        print('reportlab missing, skipping p8_text.pdf:', e)
        return
    fdir = os.path.join(os.path.dirname(reportlab.__file__), 'fonts')
    pdfmetrics.registerFont(TTFont('Vera', os.path.join(fdir, 'Vera.ttf')))
    c = canvas.Canvas(path, pagesize=(595, 842), invariant=1, pageCompression=0)
    c.setFont('Vera', 24)
    c.setFillColorCMYK(0, 0, 0, 1)
    c.drawString(40, 780, 'Vector text 24 pt: Hamburgefonstiv 0123')
    c.setFont('Vera', 6)
    c.drawString(40, 760, 'Small text 6 pt: The quick brown fox jumps over the lazy dog 0123456789')
    c.setStrokeColorCMYK(1, 0, 0, 0)
    c.setLineWidth(2)
    p = c.beginPath()
    p.moveTo(40, 600)
    p.curveTo(150, 700, 300, 500, 555, 640)
    c.drawPath(p, stroke=1, fill=0)
    c.setFillColorCMYK(0, 1, 1, 0)
    c.circle(300, 400, 80, stroke=0, fill=1)
    c.showPage()
    c.save()


def output_intent(pdf, pages, profile):
    prof = pdf.stream('/N 4 /Alternate /DeviceCMYK', open(profile, 'rb').read())
    return prof


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    table = {'p8_cmyk_steps.pdf': cmyk_steps, 'p8_spot.pdf': spot, 'p8_overprint.pdf': overprint,
             'p8_transparency.pdf': transparency, 'p8_gradient_pattern.pdf': gradient_pattern, 'p8_image.pdf': image,
             'p8_geometry.pdf': geometry}
    for name, fn in table.items():
        build(os.path.join(out, name), fn)
    text_fixture(os.path.join(out, 'p8_text.pdf'))
    if '--intent-profile' in sys.argv:
        prof = sys.argv[sys.argv.index('--intent-profile') + 1]

        def mk(pdf, pages):
            p = output_intent(pdf, pages, prof)
            oi = pdf.add('<< /Type /OutputIntent /S /GTS_PDFX /OutputConditionIdentifier (Phase8Test) /DestOutputProfile %d 0 R >>' % p)
            mk.extra_root = '/OutputIntents [%d 0 R]' % oi
            return cmyk_steps(pdf, pages)
        build(os.path.join(out, 'p8_outputintent.pdf'), mk)
    print('fixtures written to', out)


if __name__ == '__main__':
    main()
