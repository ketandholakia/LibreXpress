# Phase 3 feasibility spikes (not production fix-ups)

Run `python testdata/generate_phase3_spikes.py`, then build Release using
`cmd /c "D:\ketan\github\pdffix_desktop\build.bat"`. `phase3_spike.exe`
accepts an input PDF, a **nonexistent** output PDF path, and optionally
`spot` (merge) or `rename`. Output paths must be new; it re-opens and scans
both PDFs and renders every page. A failed comparison returns nonzero.
Outputs should be placed outside `testdata/`; no generated outputs are
committed. The single-page operator prototype handles `k` and `Tj` only;
this is proof of the MuPDF filter/resource mechanism, not a safe general
black-text fix-up.

Full exact command output, including ordered stderr markers and diagnostics:
[Release build](evidence/build.txt), [standalone CTest](evidence/ctest.txt),
[original black-text fixture](evidence/black_text.txt),
[own-resource form](evidence/form.txt), [inherited resources](evidence/inherited.txt),
[shared form](evidence/shared.txt), [spot merge](evidence/merge.txt),
[spot rename](evidence/rename.txt), [original-PDF SHA-256 gate](evidence/hashes.txt).
The printed excerpts below omit
the `stage:` markers; use the linked files for the unabridged output.

## Operator-level overprint

The filter adds a new `ExtGState` (`OP` and `op` true) to a **copy** of
the current page or form resource dictionary on `push_resources`, then
emits `gs` before a selected `Tj`. It wraps the `BT`/`ET` pair in `q`/`Q`
to limit state inheritance. MuPDF's recursive page-content filter handles
form streams and inherited page resources.

The output below uses the new testdata fixtures, and was produced with
the second command replacing the input/output names accordingly:

```text
> build\phase3_spike.exe testdata\phase3_form_own_resources.pdf <new-output.pdf>
callback changes=1
before page=1: black-text-no-overprint objects=1
after page=1: overprint objects=1
before plate=Cyan
before plate=Magenta
before plate=Yellow
before plate=Black
after plate=Cyan
after plate=Magenta
after plate=Yellow
after plate=Black
page=1 plate comparable=1 worstDiffPercent=0 note=
```

`phase3_inherited_resources.pdf` prints exactly the same output.

```text
> build\phase3_spike.exe testdata\phase3_shared_form.pdf <new-output.pdf>
callback changes=1
before page=1: black-text-no-overprint objects=1
before page=2: black-text-no-overprint objects=1
after page=1: overprint objects=1
after page=2: overprint objects=1
before plate=Cyan
before plate=Magenta
before plate=Yellow
before plate=Black
after plate=Cyan
after plate=Magenta
after plate=Yellow
after plate=Black
page=1 plate comparable=1 worstDiffPercent=0 note=
before plate=Cyan
before plate=Magenta
before plate=Yellow
before plate=Black
after plate=Cyan
after plate=Magenta
after plate=Yellow
after plate=Black
page=2 plate comparable=1 worstDiffPercent=0 note=
```

**Verdicts:** own-resource form: **works with limits** (only a simple
K-only `Tj` tested); inherited page Resources: **works with limits**
(same operator restriction); shared form: **works with limits**.
Filtering only page 1 rewrites the Form XObject shared by both pages:
page 2's black-text finding changes too. Although the original PDF and
other pages' plate appearance are unchanged, this **is not acceptable**
for a page-scoped fix-up. The source dictionary was copied, but the
shared form object in the *output* document was rewritten. A production
implementation must isolate/copy the form or treat the edit as
document-wide, and verify every affected page. No page-isolation solution
is claimed by this spike.

## Color-filter colorspace swap

`spot_dupes.pdf` actually has `Pantone 185C` and `PANTONE 185 C`
(not 485). The callback replaces a Separation colorspace array with a
copied array and renamed colorant; the existing tint/alternate is kept.
For merge, the output contains one spot plate rather than two. The
Qt-free `compareMappedPlates` helper projects the input plates through
the supplied source-name-to-destination-name map, taking a **pixelwise
maximum** for merged spots, then uses the unchanged `comparePlates`
tolerance. It checks missing source names, pixel dimensions, non-spot
renames, and non-targeted process plates. Core tests cover merge,
rename, and wrong-pixel/invalid-map failures.

```text
> build\phase3_spike.exe testdata\spot_dupes.pdf <new-output.pdf> spot
argument error: cannot find color converter
argument error: cannot find color converter
argument error: cannot find color converter
callback changes=2
before page=1: spot-duplicates objects=2
before page=1: spot-color objects=1
before page=1: spot-color objects=1
after page=1: spot-color objects=2
page=1 painted spot pixels before=11084 after=11084
before plate=Cyan
before plate=Magenta
before plate=Yellow
before plate=Black
before plate=PANTONE 185 C
before plate=Pantone 185C
after plate=Cyan
after plate=Magenta
after plate=Yellow
after plate=Black
after plate=PANTONE 185 C
page=1 plate comparable=1 worstDiffPercent=0 note=
```

```text
> build\phase3_spike.exe testdata\phase3_spot_rename.pdf <new-output.pdf> rename
argument error: cannot find color converter
argument error: cannot find color converter
callback changes=2
before page=1: spot-color objects=1
after page=1: spot-color objects=1
page=1 painted spot pixels before=51681 after=51681
before plate=Cyan
before plate=Magenta
before plate=Yellow
before plate=Black
before plate=Pantone 185C
after plate=Cyan
after plate=Magenta
after plate=Yellow
after plate=Black
after plate=PDFFIX 185
page=1 plate comparable=1 worstDiffPercent=0 note=
```

**Verdict: works with limits** for both fixtures. The diagnostics
occurred *only during extraction of plate swatch metadata*: MuPDF
`fz_lookup_fast_color_converter` lacks a converter for the spot
alternate-to-Lab request made by `stageSpotAppearance`. There are two
warnings for the two original spot plates plus one for the merged output;
the rename fixture has one before and one after. Re-opening, scanning,
rendering and comparing actual 8-bit ink pixels succeeded. This does
**not** prove color-management correctness of unavailable Lab swatches.
Shadings, patterns, images, nested forms, differing tint functions,
transparent spot overlaps, alternate preservation across documents, and
multi-page spots were **not verified**. The pixelwise-maximum model is
tested only on this merge fixture. No RGB-to-CMYK, hairline, UI or
production fix-up was added.
