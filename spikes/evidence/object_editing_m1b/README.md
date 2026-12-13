# M1B evidence — development-only, read-only

Starting branch `feature/object-ink-editing` at `ef456cc`; no production
paths changed. Build via `spikes/object_editing_m1b/build_probe.cmd` (pinned
MuPDF 1.28.7); regenerate into an **empty** directory via
`python spikes/object_editing_m1b/generate_fixtures.py OUTPUT`.
Run matrix:

```text
python spikes/object_editing_m1b/run_matrix.py \
  D:\ketan\github\pdffix_objectedit_deps\m1b\object_editing_m1b_lexer.exe \
  D:\ketan\github\pdffix_objectedit_deps\m1a\object_editing_m1a_probe.exe \
  spikes/evidence/object_editing_m1b/fixtures \
  spikes/evidence/object_editing_m1b/matrix.json
```

The first local matrix attempt was **invalid**: Windows treated the original
`unbalanced_q.pdf` and `unbalanced_Q.pdf` as the same filename. The generator
was corrected to `unclosed_save.pdf` and `extra_restore.pdf`; the affected
generated directory was replaced, and the matrix rerun. The checked-in
matrix and manifest represent only the corrected 18 unique PDFs.
Independently regenerated 19 artifacts (18 PDFs plus truth manifest) in
`C:\Users\Ketan\AppData\Local\Temp\opencode\object_editing_m1b_repro`;
all SHA-256 hashes matched.

Corrected matrix: **18/18** truth checks, **18/18** stable repeated-run
locator lines, **18/18** unchanged file SHA-256. Nine restricted lexical
acceptances and nine explicit rejections. Twelve source paint tokens are
reported in accepted cases; rejected partial streams can emit provisional
tokens before the **whole-page reject** and are never eligible. No accepted
case had a wrong independently authored stream/member/fingerprint/ordinal/
token/range (0 false-positive accepted lexical locators in this tiny
fixture set, **not** a general safety claim). Existing M1A observer independently
accepted 7/18, including the `clip.pdf` case rejected by the lexical gate;
this is a concrete reason not to infer editable identity from observer count.

The 18 tiny-fixture lexer measurements were 0.066–0.110 ms/page and
196,608–245,760 bytes working-set delta including process/decoder effects.
These are neither allocator peak measurements nor large-PDF performance.
M1A observer timings are retained verbatim in `matrix.json`; it was run
separately, not as a same-run source-event↔scanner join.

No production build/tests were repeated after changing only `docs/` and
`spikes/`; the previously passed 32/32 CTest and 23/23 golden baseline is
reused, and the golden reference SHA-256 was rechecked. No PDF was rewritten.
