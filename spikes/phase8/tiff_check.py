"""Phase 8.0 independent TIFF checker (no libtiff, no Pillow for decoding of None/PackBits/LZW/Deflate).
Parses classic TIFF and BigTIFF, decodes every strip, reverses predictor 2, compares with the .raw expected pixels.
CCITT G4 is decoded by a small in-file T.6 decoder."""
import struct, zlib, sys, json, os, glob

TYPES = {1: ('B', 1), 2: ('c', 1), 3: ('H', 2), 4: ('I', 4), 5: ('II', 8), 6: ('b', 1), 7: ('B', 1), 8: ('h', 2), 9: ('i', 4),
         10: ('ii', 8), 11: ('f', 4), 12: ('d', 8), 16: ('Q', 8), 17: ('q', 8), 18: ('Q', 8)}

def parse(path):
    d = open(path, 'rb').read()
    bo = '<' if d[:2] == b'II' else '>'
    ver = struct.unpack(bo + 'H', d[2:4])[0]
    big = ver == 43
    if big:
        off = struct.unpack(bo + 'Q', d[8:16])[0]
    else:
        off = struct.unpack(bo + 'I', d[4:8])[0]
    ifds = []
    while off:
        if big:
            n = struct.unpack(bo + 'Q', d[off:off + 8])[0]; p = off + 8; esz = 20
        else:
            n = struct.unpack(bo + 'H', d[off:off + 2])[0]; p = off + 2; esz = 12
        tags = {}
        for i in range(n):
            e = d[p + i * esz:p + (i + 1) * esz]
            if big:
                tag, typ, cnt = struct.unpack(bo + 'HHQ', e[:12]); vfield = e[12:20]; inl = 8
            else:
                tag, typ, cnt = struct.unpack(bo + 'HHI', e[:8]); vfield = e[8:12]; inl = 4
            fmt, sz = TYPES[typ]
            total = sz * cnt
            if total <= inl:
                raw = vfield[:total]
            else:
                vo = struct.unpack(bo + ('Q' if big else 'I'), vfield)[0]
                raw = d[vo:vo + total]
            if typ == 2:
                val = raw.rstrip(b'\0').decode('latin1')
            elif typ in (5, 10):
                vals = struct.unpack(bo + fmt[0] * (2 * cnt), raw)
                val = [vals[i] / vals[i + 1] for i in range(0, len(vals), 2)]
            elif typ in (1, 7):
                val = raw
            else:
                val = list(struct.unpack(bo + fmt * cnt, raw))
            tags[tag] = (typ, cnt, val)
        ifds.append(tags)
        q = p + n * esz
        off = struct.unpack(bo + ('Q' if big else 'I'), d[q:q + (8 if big else 4)])[0]
    return d, ifds, big

def lzw_decode(data):
    out = bytearray(); table = None; nbits = 9; buf = 0; bits = 0; i = 0; prev = None
    def reset():
        return [bytes([k]) for k in range(256)] + [None, None]
    table = reset()
    while True:
        while bits < nbits:
            if i >= len(data): return bytes(out)
            buf = (buf << 8) | data[i]; i += 1; bits += 8
        code = (buf >> (bits - nbits)) & ((1 << nbits) - 1); bits -= nbits; buf &= (1 << bits) - 1
        if code == 257: return bytes(out)
        if code == 256:
            table = reset(); nbits = 9; prev = None; continue
        if prev is None:
            ent = table[code]
        else:
            if code < len(table) and table[code] is not None: ent = table[code]
            elif code == len(table): ent = prev + prev[:1]
            else: raise ValueError('bad lzw code')
            table.append(prev + ent[:1])
        out += ent; prev = ent
        n = len(table)
        if n >= 4095 - 0: pass
        if n + 1 >= 2048: nbits = 12
        elif n + 1 >= 1024: nbits = 11
        elif n + 1 >= 512: nbits = 10
        else: nbits = 9

def packbits(data, expect):
    out = bytearray(); i = 0
    while i < len(data) and len(out) < expect:
        n = data[i]; i += 1
        if n < 128: out += data[i:i + n + 1]; i += n + 1
        elif n > 128: out += bytes([data[i]]) * (257 - n); i += 1
    return bytes(out)

# ---- CCITT G4 (T.6) decoder, enough for round-trip checking ----
def _codes():
    white_term = ['00110101','000111','0111','1000','1011','1100','1110','1111','10011','10100','00111','01000','001000','000011','110100','110101','101010','101011','0100111','0001100','0001000','0010111','0000011','0000100','0101000','0101011','0010011','0100100','0011000','00000010','00000011','00011010','00011011','00010010','00010011','00010100','00010101','00010110','00010111','00101000','00101001','00101010','00101011','00101100','00101101','00000100','00000101','00001010','00001011','01010010','01010011','01010100','01010101','00100100','00100101','01011000','01011001','01011010','01011011','01001010','01001011','00110010','00110011','00110100']
    white_mk = {64:'11011',128:'10010',192:'010111',256:'0110111',320:'00110110',384:'00110111',448:'01100100',512:'01100101',576:'01101000',640:'01100111',704:'011001100',768:'011001101',832:'011010010',896:'011010011',960:'011010100',1024:'011010101',1088:'011010110',1152:'011010111',1216:'011011000',1280:'011011001',1344:'011011010',1408:'011011011',1472:'010011000',1536:'010011001',1600:'010011010',1664:'011000',1728:'010011011'}
    black_term = ['0000110111','010','11','10','011','0011','0010','00011','000101','000100','0000100','0000101','0000111','00000100','00000111','000011000','0000010111','0000011000','0000001000','00001100111','00001101000','00001101100','00000110111','00000101000','00000010111','00000011000','000011001010','000011001011','000011001100','000011001101','000001101000','000001101001','000001101010','000001101011','000011010010','000011010011','000011010100','000011010101','000011010110','000011010111','000001101100','000001101101','000011011010','000011011011','000001010100','000001010101','000001010110','000001010111','000001100100','000001100101','000001010010','000001010011','000000100100','000000110111','000000111000','000000100111','000000101000','000001011000','000001011001','000000101011','000000101100','000001011010','000001100110','000001100111']
    black_mk = {64:'0000001111',128:'000011001000',192:'000011001001',256:'000001011011',320:'000000110011',384:'000000110100',448:'000000110101',512:'0000001101100',576:'0000001101101',640:'0000001001010',704:'0000001001011',768:'0000001001100',832:'0000001001101',896:'0000001110010',960:'0000001110011',1024:'0000001110100',1088:'0000001110101',1152:'0000001110110',1216:'0000001110111',1280:'0000001010010',1344:'0000001010011',1408:'0000001010100',1472:'0000001010101',1536:'0000001011010',1600:'0000001011011',1664:'0000001100100',1728:'0000001100101'}
    ext = {1792:'00000001000',1856:'00000001100',1920:'00000001101',1984:'000000010010',2048:'000000010011',2112:'000000010100',2176:'000000010101',2240:'000000010110',2304:'000000010111',2368:'000000011100',2432:'000000011101',2496:'000000011110',2560:'000000011111'}
    W = {c: i for i, c in enumerate(white_term)}; W.update({c: k for k, c in white_mk.items()}); W.update({c: k for k, c in ext.items()})
    B = {c: i for i, c in enumerate(black_term)}; B.update({c: k for k, c in black_mk.items()}); B.update({c: k for k, c in ext.items()})
    return W, B
_W, _B = _codes()

def g4_decode_strip(data, w, rows):
    bits = ''.join(format(b, '08b') for b in data); pos = 0
    ref = [w, w]  # changing elements of reference line (all white)
    out = []
    def run(color):
        nonlocal pos
        total = 0; tab = _W if color == 0 else _B
        while True:
            for l in range(2, 14):
                c = bits[pos:pos + l]
                if c in tab:
                    pos += l; v = tab[c]; total += v
                    if v < 64: return total
                    break
            else: raise ValueError('bad run code')
    for _ in range(rows):
        cur = []; a0 = -1; color = 0
        while a0 < w:
            # find b1: first changing element on ref to the right of a0 with colour opposite to current colour
            def b1_b2():
                i = 0
                while i < len(ref) and (ref[i] <= a0 or (i % 2) != color): i += 1
                b1 = ref[i] if i < len(ref) else w
                b2 = ref[i + 1] if i + 1 < len(ref) else w
                return b1, b2
            b1, b2 = b1_b2()
            if bits.startswith('1', pos): pos += 1; a1 = b1; mode = 'V0'
            elif bits[pos:pos + 3] == '011': pos += 3; a1 = b1 + 1
            elif bits[pos:pos + 3] == '010': pos += 3; a1 = b1 - 1
            elif bits[pos:pos + 3] == '001':
                pos += 3
                r1 = run(color); r2 = run(1 - color)
                s = max(a0, 0)
                cur += [s + r1, s + r1 + r2]; a0 = s + r1 + r2; continue
            elif bits[pos:pos + 4] == '0001': pos += 4; a0 = b2; continue
            elif bits[pos:pos + 6] == '000011': pos += 6; a1 = b1 + 2
            elif bits[pos:pos + 6] == '000010': pos += 6; a1 = b1 - 2
            elif bits[pos:pos + 7] == '0000011': pos += 7; a1 = b1 + 3
            elif bits[pos:pos + 7] == '0000010': pos += 7; a1 = b1 - 3
            else: raise ValueError('bad g4 mode at %d' % pos)
            cur.append(a1); a0 = a1; color ^= 1
        cur = [c for c in cur if c < w]
        # build row bits: colour 0 = white run, transitions toggle
        row = bytearray((w + 7) // 8); x = 0; col = 0; ch = list(cur) + [w]
        prev = 0
        for c in ch:
            if col == 1:
                for xx in range(prev, c): row[xx >> 3] |= 0x80 >> (xx & 7)
            prev = c; col ^= 1
        out.append(bytes(row)); ref = cur + [w, w]
    return b''.join(out)

def decode(path):
    d, ifds, big = parse(path)
    pages = []
    info = []
    for t in ifds:
        g = lambda k, dflt=None: (t[k][2][0] if k in t and isinstance(t[k][2], list) else (t[k][2] if k in t else dflt))
        w, h, bps, comp, spp = g(256), g(257), g(258, 1), g(259, 1), g(277, 1)
        photo, rps, pred = g(262), g(278, h), g(317, 1)
        offs, cnts = t[273][2], t[279][2]
        rowbytes = (w * spp * bps + 7) // 8
        rows = bytearray()
        for si, (o, c) in enumerate(zip(offs, cnts)):
            raw = d[o:o + c]
            n = min(rps, h - si * rps)
            want = n * rowbytes
            if comp == 1: s = raw
            elif comp == 5: s = lzw_decode(raw)
            elif comp in (8, 32946): s = zlib.decompress(raw)
            elif comp == 32773: s = packbits(raw, want)
            elif comp == 4: s = g4_decode_strip(raw, w, n)
            else: raise ValueError('comp %d' % comp)
            s = bytearray(s[:want])
            if len(s) != want: raise ValueError('strip %d short: %d != %d' % (si, len(s), want))
            if pred == 2 and bps == 8:
                for r in range(n):
                    base = r * rowbytes
                    for i in range(spp, rowbytes):
                        s[base + i] = (s[base + i] + s[base + i - spp]) & 255
            rows += s
        pages.append(bytes(rows))
        info.append(dict(w=w, h=h, bps=bps, spp=spp, comp=comp, photo=photo, pred=pred, strips=len(offs),
                         xres=g(282), yres=g(283), resunit=g(296), inkset=g(332), icc=(t[34675][1] if 34675 in t else 0),
                         fill=g(266), orient=g(274)))
    return big, info, pages

if __name__ == '__main__':
    outdir = sys.argv[1]
    ok = fail = 0; lines = []
    for jf in sorted(glob.glob(os.path.join(outdir, '*.json'))):
        m = json.load(open(jf, encoding='utf-8'))
        try:
            big, info, pages = decode(m['path'].replace('\\\\?\\', '\\\\?\\') if m['path'].startswith('\\\\?\\') else m['path'])
            exp = open(os.path.join(outdir, m['name'] + '.raw'), 'rb').read()
            got = b''.join(pages)
            checks = []
            checks.append(('pixels', got == exp))
            checks.append(('pages', len(pages) == m['pages']))
            i0 = info[0]
            checks.append(('dims', (i0['w'], i0['h']) == (m['w'], m['h'])))
            checks.append(('bps/spp', (i0['bps'], i0['spp']) == (m['bps'], m['spp'])))
            checks.append(('photo', i0['photo'] == m['photo']))
            checks.append(('comp', i0['comp'] == m['compression']))
            checks.append(('bigtiff', big == bool(m['big'])))
            checks.append(('dpi', abs(i0['xres'] - m.get('dpi', 2540)) < 0.01 and i0['resunit'] == 2))
            checks.append(('icc', i0['icc'] == m['icc']))
            if m['spp'] == 4: checks.append(('inkset', i0['inkset'] == 1))
            good = all(c[1] for c in checks)
            bad = [c[0] for c in checks if not c[1]]
        except Exception as e:
            good = False; bad = ['EXC ' + repr(e)]
        ok += good; fail += (not good)
        lines.append('%-4s %-42s %s' % ('PASS' if good else 'FAIL', m['name'], ','.join(bad)))
    print('\n'.join(lines)); print('pass=%d fail=%d' % (ok, fail))
    if ok + fail == 0:
        print('ERROR: no *.json test cases found in %s' % outdir, file=sys.stderr)
        sys.exit(2)
    sys.exit(1 if fail else 0)
