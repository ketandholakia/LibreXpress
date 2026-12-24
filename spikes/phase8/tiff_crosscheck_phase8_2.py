"""Phase 8.2 cross-check: decode TIFFs written by the production backend with the independent pure-Python decoder (tiff_check.py: own
IFD parser, LZW, PackBits, inflate via zlib, predictor; no libtiff) and print container/tags and a SHA-256 of the decoded samples.
usage: python tiff_crosscheck_phase8_2.py file.tif [...]   (pages are hashed individually)
Also prints the pixel at a few fixed PDF-space points for perf_a4.pdf (cyan block at 20..168 x 20..140 pt etc.) when --a4 is given."""
import hashlib, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tiff_check

a4 = '--a4' in sys.argv
for path in [a for a in sys.argv[1:] if not a.startswith('--')]:
    big, info, pages = tiff_check.decode(path)
    for i, (inf, px) in enumerate(zip(info, pages)):
        print('%s page=%d big=%s %dx%d bps=%d spp=%d comp=%d photo=%s pred=%s inkset=%s strips=%d res=%s/%s unit=%s decoded=%d sha256=%s' % (
            os.path.basename(path), i + 1, big, inf['w'], inf['h'], inf['bps'], inf['spp'], inf['comp'], inf['photo'], inf['pred'], inf['inkset'],
            inf['strips'], inf['xres'], inf['yres'], inf['resunit'], len(px), hashlib.sha256(px).hexdigest()))
        if a4 and i == 0 and inf['spp'] == 4:
            dpi = inf['xres']; s = dpi / 72.0
            def at(xpt, ypt_from_bottom):
                x = int(xpt * s); y = int(inf['h'] - ypt_from_bottom * s)
                o = (y * inf['w'] + x) * 4
                return tuple(px[o:o + 4])
            print('  cyan block @ (30,30) pt  =', at(30, 30), ' magenta @ (%.0f,30) =' % (595.276 / 3 + 10), at(595.276 / 3 + 10, 30),
                  ' paper @ (580,830) =', at(580, 830))
