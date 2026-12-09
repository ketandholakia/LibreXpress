import os, re, sys

tmp = os.environ['TEMP']

def parse(path):
    results = {}
    cur = None
    for line in open(os.path.join(tmp, path), encoding='utf-8'):
        m = re.match(r'page=(\d+) dpi=\d+ .*count=(\d+)', line)
        if m:
            cur = int(m.group(1))
            results[cur] = (int(m.group(2)), [])
            continue
        m2 = re.search(r'format=(\S+) text=(\S+)', line)
        if m2 and cur is not None:
            results[cur][1].append((m2.group(1), m2.group(2)))
    return results

def parse_expected(path):
    expected = {}
    for line in open(path, encoding='utf-8'):
        m = re.match(r'page (\d+): (\S+) \u2014 expected (\S+) text (\S+);', line)
        if m:
            expected[int(m.group(1))] = m.group(4)
        m2 = re.match(r'page (\d+): (\S+) \u2014 must not decode', line)
        if m2:
            expected[int(m2.group(1))] = None
    return expected

exp = parse_expected(r'D:\ketan\github\pdffix_integration\testdata\phase5_barcodes_expected.txt')
runs = [('300', parse('spike_300.txt')), ('384', parse('spike_384.txt')), ('600', parse('spike_600.txt'))]

print('page  expected_text      ' + '   '.join(f'{d} dpi' for d, _ in runs))
all_ok = True
for page in sorted(exp):
    want = exp[page]
    cells = []
    for _, r in runs:
        count, found = r.get(page, (0, []))
        got = found[0][1] if found else None
        if want is None:
            ok = count == 0
            cells.append('none' if ok else 'DECODED!')
        else:
            ok = got == want
            cells.append('ok' if ok else ('no-decode' if count == 0 else 'MISMATCH'))
        all_ok = all_ok and ok
    print(f'{page:4d}  {str(want):18s} ' + '  '.join(f'{c:10s}' for c in cells))

print()
neg_ok = all(r.get(p, (0, []))[0] == 0 for _, r in runs for p in (17, 18))
print('negative pages 17/18 never decode at 300/384/600 dpi:', neg_ok)

# DPI-limit probes: report the minimum dpi at which each decodes.
for page in (9, 14, 15):
    want = exp[page]
    min_dpi = next((d for d, r in runs if any(f == want for _, f in r.get(page, (0, []))[1])), None)
    print(f'page {page} ({want if want else "negative"}): min decoding dpi = {min_dpi}')

all_ok = all_ok and neg_ok
print('OVERALL:', 'ALL EXPECTATIONS MATCH' if all_ok else 'DIFFERENCES FOUND')
sys.exit(0 if all_ok else 1)
