# OE-3B evidence

See `docs/prepress/OE3B_SPOT_ELIGIBILITY_REPORT.md` for the audit and boundary.

`feasibility_before_activation.log` was captured before production eligibility
changed. The development mode is:

```
oe3a_spot_tint_probe.exe --oe3b-fonts
```

The production-entry-point matrix is a new serial CTest target,
`oe3b_spot_eligibility_test`, running:

```
oe3a_spot_tint_probe.exe --oe3b-production
```

It admits ordinary-font fixtures through actual eligibility, rule creation
and verified Save As, and rejects used/unused Type 3, unknown/malformed
font resources and unresolved selections before output. Fonts are loaded
from `C:/Windows/Fonts/arial.ttf` for embedded TrueType/CID fixtures; no
font bytes are redistributed. Whole font graphs and rendered results are
compared to independently authored expected PDFs.

`local_*` and `fresh_*` record Release build, serial tests, goldens, scanner
checks, pool definitions, source/checkpoint provenance and executable hashes.
The original Stage A and A1 controls and production Form rejection matrix
are retained. Their known unguarded inherited-Form failure must still
exit 1; production must refuse those documents before output.

`ui/` captures the existing supported/rejected dialog and Before/After
under Qt offscreen, now using an ordinary-font label fixture. These do not
claim real desktop DPI or screen-reader qualification.
