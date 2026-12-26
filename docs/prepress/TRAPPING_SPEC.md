# Trapping

Status: **stage 1 implemented (2026-12-25) in `File > Trapping...`. Not yet tried in a RIP or on press. Stage 2 is not approved.** Section 10 lists the decisions.

## 1. Purpose

When two plates are printed slightly out of register, a light gap or a wrong colour shows where two colours meet.
A trap is a narrow strip that lets one colour reach a little into the other, printed with overprint, so no gap shows.

LibreXpress would add the traps as new objects in a **new PDF**. The artwork itself is not changed.

**Do not use this if the RIP or the plate maker already traps.** Two sets of traps make wrong plates.

## 2. Sources

This design uses the public PDF standard, the MuPDF headers and source, this repository, and common prepress
practice. No other product's internals were analysed.

Public sources give flexo trap widths from about 0.05 to 0.25 mm (for example
[Elopak's flexo design guide](https://design-guide.elopak.com/na-me/products/purepak-flexo)). No single standard was
found, so the width is always the user's choice.

## 3. Scope

| Feature | Stage 1 | Stage 2 |
|---|---|---|
| Traps where two flat colours touch | Yes | Yes |
| Choice of width, and of inks that are never trapped | Yes | Yes |
| Changing the direction for a pair of colours | Yes | Yes |
| Gradients and images | No, listed | Yes, if approved |
| Small text and thin lines | No, listed | To be decided |
| Black with a support colour under it (keeping the support back) | No | Yes |
| Editing single traps by hand | No | No |

## 4. Rules

### 4.1 Where a trap is needed

For two touching colours A and B, a trap is needed only if **all** of these are true:

1. Going from A to B, at least one ink goes up and at least one goes down, each by 10 % or more. White paper next to a
   colour, or a colour that contains all the inks of its neighbour, needs no trap.
2. The inks both sides share are not enough to hide a gap: the colour made of the smaller value of each ink has a
   neutral density at least 0.1 below that of A and of B.
3. Both areas are at least three trap widths wide at that place.

Edges that are skipped because of rule 3, or because a side is a gradient or image, are counted and marked in the
preview.

### 4.2 Which colour spreads

The lighter colour spreads into the darker one, so the darker shape keeps its form. Lightness is a neutral density
figure worked out from the fixed process-ink densities (`Cyan = 0.61`, `Magenta = 0.76`, `Yellow = 0.16`, `Black = 1.70`,
scaled by tint) and from the colour LibreXpress displays for each spot ink. It is an estimate, especially for spot inks and
metallics, so the window lists each pair of colours with its direction, and the user can reverse or switch off a pair.
Two colours whose densities differ by less than 0.1 are listed and not trapped until the user chooses.

### 4.3 What is drawn

- A strip of the chosen width inside the receiving colour, along the shared edge.
- Only the inks of the spreading colour that are **higher** there than in the receiving colour, at their own values.
- Overprint on, with `/OPM 1`, so inks that are not named are left alone. A spot ink is painted in its own
  Separation space.
- All traps go in one optional content layer named `Trap`, and the page records that it was trapped.

### 4.4 Inks left out

The die-line ink of the active profile, inks named like white or varnish, and any ink the user switches off are never
spread and never received into. A cut line drawn in a process colour cannot be recognised by its ink. Rule 4.1.3
normally skips it because it is thin, and the preview shows what will be trapped.

## 5. Refusals

No file is written for: a page that does not blend in CMYK, a step and repeat layout (trap the label first), a page
that is already marked as trapped, damaged page content, unsaved changes, or an existing output name.

## 6. Checks before the file is kept

Compared with the original at 1200 ppi, plate by plate:

1. No plate loses ink anywhere.
2. A plate gains ink only inside a listed trap strip, with 0.03 mm tolerance.
3. Every listed trap is at least the chosen width minus 0.03 mm.
4. Left-out inks and pages that were not trapped are unchanged. No ink is added or removed.

## 7. User interface

**File > Trapping...**: the width, the list of inks, the list of colour pairs with their direction, and a preview that
shows the traps in a strong colour and marks skipped edges. **Create PDF...** suggests `<name>_trapped.pdf`.

## 8. How it would be built

Flat areas are found in the plates at 1200 ppi, in tiles, as for the white plate. The strip is the receiving area
within one trap width of the spreading area. The exact shrink and grow functions in `core/PlateShape` and its contour
tracing turn the strip into vector paths. Time and memory limits are set after a first measurement; the white plate
takes about 10 s for a 200 x 150 mm label.

## 9. What was measured (2026-12-25)

- **Drawing method** (generated page, Ghostscript 8.64, 720 ppi): 0.5 pt overprint strips of a yellow and magenta colour
  into cyan, and of cyan into a spot green. Each spread ink gained exactly the strip. No plate lost ink.
- **A real roll label** (180 x 63 mm, three printing colours plus a cut line in process magenta): after the cut line is
  left out, **no edge needs a trap**. Colours meet white paper, or two tints of the same spot ink. This label cannot be
  used to judge the feature.

Not measured: finding the flat areas on complex artwork, speed, and any result in a RIP or on press.

## 10. Decisions

| # | Question | Suggestion |
|---|---|---|
| 1 | Does the RIP or plate maker already trap? | **Decided 2026-12-25: they do not**, so LibreXpress has to |
| 2 | Default width | **Decided 2026-12-25: 0.15 mm**, changeable for each job |
| 3 | A real job that needs traps, for testing | Owner picks one |
| 4 | Lighter into darker, with a list to reverse pairs | **Approved 2026-12-25** |
| 5 | No traps on small text and thin lines in stage 1 | **Approved 2026-12-25** |

## 11. Acceptance tests (stage 1)

Generated pages: two process colours; process against spot; two spots; a colour against paper (no trap); a shared ink
that hides the gap (no trap); equal densities (listed); thin line and small text (skipped, marked); die-line and white
ink (left out); gradient and image (listed); rotated page; refusals; and a forged file with a trap that is too wide,
too narrow or missing, which the check must refuse.
