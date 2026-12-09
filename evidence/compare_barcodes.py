"""Barcode fixture verification: compare phase5_barcode_spike decode runs
against testdata/phase5_barcodes_expected.txt and emit a per-page report.

Usage:  python compare_barcodes.py [worktree_root]

Reads spike outputs from %TEMP%/spike_<dpi>.txt (300/384/600) produced by:
    phase5_barcode_spike --decode testdata/phase5_barcodes.pdf <dpi> > %TEMP%/spike_<dpi>.txt

Writes evidence/barcode_comparison.md with one row per fixture page:
expected text, decoded text at each tested dpi, result, classification.

Note on thresholds: the tested DPI set is fixed (300/384/600). For pages that
only decode at some DPIs, the script reports the LOWEST SUCCESSFUL TESTED DPI
- it does not extrapolate a true minimum below the tested set.
"""

import os, re, sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXPECTED = os.path.join(ROOT, 'testdata', 'phase5_barcodes_expected.txt')
OUT = os.path.join(ROOT, 'evidence', 'barcode_comparison.md')
TESTED_DPIS = ('300', '384', '600')


def parse_spike(path):
    results = {}
    cur = None
    for line in open(path, encoding='utf-8'):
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
    """{page: (name, expected_text_or_None)}"""
    expected = {}
    for line in open(path, encoding='utf-8'):
        m = re.match(r'page (\d+): (\S+) — expected (\S+) text (\S+);', line)
        if m:
            expected[int(m.group(1))] = (m.group(2), m.group(4))
        m2 = re.match(r'page (\d+): (\S+) — must not decode', line)
        if m2:
            expected[int(m2.group(1))] = (m2.group(2), None)
    return expected


def main():
    tmp = os.environ['TEMP']
    exp = parse_expected(EXPECTED)
    runs = {dpi: parse_spike(os.path.join(tmp, f'spike_{dpi}.txt')) for dpi in TESTED_DPIS}

    rows, wrong_text, neg_fail = [], 0, 0
    for page in sorted(exp):
        name, want = exp[page]
        decoded = {}
        for dpi in TESTED_DPIS:
            count, found = runs[dpi].get(page, (0, []))
            decoded[dpi] = found[0][1] if found else None
            if len(found) > 1:
                decoded[dpi] = found[0][1] + f' (+{len(found)-1} more)'

        if want is None:
            ok = all(runs[d].get(page, (0, []))[0] == 0 for d in TESTED_DPIS)
            if not ok:
                neg_fail += 1
            result = 'pass' if ok else 'FAIL: decoded'
            classification = 'negative-control' + (' (pass)' if ok else ' (FAIL)')
            min_dpi = '—'
            expected_disp = '(must not decode)'
        else:
            successes = [int(d) for d in TESTED_DPIS if decoded[d] == want]
            ok = bool(successes)
            wrong = any(decoded[d] is not None and decoded[d] != want for d in TESTED_DPIS)
            result = ('ok' if ok else ('no-decode' if all(runs[d].get(page, (0, []))[0] == 0 for d in TESTED_DPIS)
                                       else 'MISMATCH'))
            if not successes:
                min_dpi = 'not decoded at tested DPIs'
                classification = 'decode-limit finding'
            else:
                min_dpi = f'{min(successes)} dpi (lowest successful tested dpi)'
                classification = ('decode-ok' if min(successes) == int(min(TESTED_DPIS))
                                  else 'decode-ok (dpi-limited)')
            expected_disp = want
            if wrong:
                wrong_text += 1

        rows.append((page, name, expected_disp,
                     decoded['300'] or '-', decoded['384'] or '-', decoded['600'] or '-',
                     result, classification, min_dpi))

    lines = []
    lines.append('# Barcode fixture comparison (integrated build)')
    lines.append('')
    lines.append('Source: `phase5_barcode_spike --decode testdata/phase5_barcodes.pdf <dpi>` at the '
                 'tested DPI set 300/384/600, compared against `testdata/phase5_barcodes_expected.txt`. '
                 'The fixture has **20 pages** (`phase5_barcodes_placement.csv` is 21 lines: 1 header + '
                 '20 data rows). Regenerate the inputs and this report with the commands in the script '
                 'docstring.')
    lines.append('')
    lines.append('| Page | Fixture | Expected text | Decoded @300 | Decoded @384 | Decoded @600 | Result | Classification |')
    lines.append('|---|---|---|---|---|---|---|---|')
    for page, name, want, d3, d4, d6, result, cls, _ in rows:
        lines.append(f'| {page} | {name} | {want} | {d3} | {d4} | {d6} | {result} | {cls} |')
    lines.append('')
    lines.append('## Decode thresholds (lowest successful tested DPI)')
    lines.append('')
    for page, name, want, d3, d4, d6, result, cls, min_dpi in rows:
        if want not in ('(must not decode)',):
            lines.append(f'- page {page} `{name}`: {min_dpi}')
    lines.append('')
    finding_pages = [r[0] for r in rows if r[7] == 'decode-limit finding']
    if wrong_text == 0 and neg_fail == 0:
        verdict = ('no mismatches; negative controls pass; '
                   f'{len(finding_pages)} decode-limit finding(s)'
                   + (f' (pages {", ".join(map(str, finding_pages))})' if finding_pages else ''))
    else:
        verdict = f'FAIL: {wrong_text} wrong-text page(s), {neg_fail} negative-control failure(s)'
    lines.append(f'OVERALL: {verdict}')
    lines.append('')

    open(OUT, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines))
    print('\n'.join(lines))
    sys.exit(0 if wrong_text == 0 and neg_fail == 0 else 1)


if __name__ == '__main__':
    main()
