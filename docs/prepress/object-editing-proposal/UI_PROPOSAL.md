# UI proposal: selected-object toolbar and Ink Colour Editor

**Planning only.** Use LibreXpress's Qt 6 theme tokens, `ToolbarGroup`,
`SectionHeader`, action registry and existing swatch/accessibility conventions;
the ink-led grid, fixed numeric columns and plate-status indicators make the
interface distinct from the existing generic Replace Colour dialog. Illustrative
wireframes, not implemented widgets. No supplied screenshot file was available
in this workspace; the ink-first layout follows the stated reference direction
without claiming pixel-accurate reproduction.

## Persistent selected-object properties toolbar

Dock above the canvas (not on artwork), visible while selection exists and
stable when the pointer moves. Keep the existing Objects-panel summary and
the Alt-key hover inspector independent. Compact groups can collapse to a
popover at narrow widths without concealing selection count or edit access.

```text
┌─ Selection  3 objects · Path + Text ────────────────────────────────────────────┐
│ X [12.4] Y [8.2] W [31.0] H [17.5] mm  (read-only, combined bounds)          │
│ Fill [■ Mixed…]  Stroke [□ None…]  Width [0.35 pt / mixed]  [Edit selected…]   │
│ OP fill [On/mixed]  OP stroke [Off/N/A]  OPM [1/mixed]  α [85% / mixed]       │
│ Image: 300×420 px · 254×252 ppi · ICC [if image selected]          [Clear ×] │
└─────────────────────────────────────────────────────────────────────────────────┘
```

For single selection show object type and object bounds; for multiple show
count, constituent types, and union bounds. X/Y/W/H and stroke width are
initially **read-only** (not promised as editable). Fill/stroke swatches open
the Ink Colour Editor with that channel selected; absence, mixed and
unsupported states are labeled, not represented by a misleading swatch.
OP fill/stroke and the **single shared OPM** indicator display effective
values when known, otherwise Mixed/Unknown/N/A; alpha and image colour
space, pixel dimensions, effective PPI and ICC flag appear only when
available. Do not claim geometry precision beyond scanner bounds/clipping.

## Ink Colour Editor: light theme wireframe

```text
╭─ Edit selected objects · Ink colour ────────────────────────────────╮
│ 3 selected · 2 editable · 1 unavailable           [● Live swatch]  │
│ Paint  (• Fill) ( Stroke) ( Both)    [Pick object colour ◉]         │
│ Mode   ( No colour) (• Solid)       Gradient ▧  Pattern ▧          │
│                                    (future: unavailable)           │
├─ DOCUMENT INKS ─────────────────────────────────────────────────────┤
│ Ink                   Tint %       Plate / overprint              │
│ [■] Cyan              [  0.0 ]     [Info: governed by OP+OPM]    │
│ [■] Magenta           [ 15.0 ]     [Info: governed by OP+OPM]    │
│ [■] Yellow            [  0.0 ]     [Info: governed by OP+OPM]    │
│ [■] Black             [100.0 ]     [Info: governed by OP+OPM]    │
│ [□] PANTONE 485 C      [ 42.5 ]     [Per-ink OP: unavailable ▧]   │
│ [□] Opaque White       [  0.0 ]     [Per-ink OP: unavailable ▧]   │
│ [◇] Varnish            [  —   ]     [Absent from this paint]      │
│ [◇] DieCut             [  —   ]     [Absent from this paint]      │
│ [scroll for further spots; exact PDF names shown, tooltip full]   │
├─────────────────────────────────────────────────────────────────────┤
│ Process TAC: 115.0% / 300% active profile limit  ✓              │
│ Object OP  Fill [Preserve ▾]   Stroke [Preserve ▾]                │
│ Shared OPM [Preserve ▾]   [View separations]                      │
│ [Reset]                 [Preview] [Apply] [Cancel]               │
╰─────────────────────────────────────────────────────────────────────╯
```

Swatch glyphs illustrate ink colour only; never encode state by colour
alone. Make the grid scroll internally with a fixed-height dialog and fixed
footer (roughly 520–620 logical px wide, subject to text scaling). Four
standard process rows appear even when absent (then tint unavailable); the
spot list comes from the current document ink inventory, including white,
varnish, die-line and other technical inks. Preserve **exact PDF ink names**,
not normalized aliases. An ink present at 0% shows `0.0`; an ink omitted
from the selected paint shows `— / absent`, not an editable zero.

## Dark theme wireframe

```text
╔═ Edit selected objects · Ink colour ═══════════════════════════════╗
║ 3 selected · Mixed fill           [◉ LIVE INK PROOF · approx.]    ║
║ [Fill ●] [Stroke ○] [Both ○]   [◉ Pick object]                   ║
║ [No colour ○] [Solid ●]   [Gradient ▧] [Pattern ▧]              ║
╠═ Ink / exact colourant name ══ Tint % ══ Plate behavior ══════════╣
║ [■] Cyan                   [  —  ]  absent / unavailable          ║
║ [■] Magenta                [  —  ]  absent / unavailable          ║
║ [■] Yellow                 [  —  ]  absent / unavailable          ║
║ [■] Black                  [  —  ]  absent / unavailable          ║
║ [■] PANTONE 485 C          [ MIXED ] per-ink OP ▧ not proven      ║
║ [□] Opaque White           [ 100 ] per-ink OP ▧ not proven       ║
║ [□] Varnish                [   0 ] present at 0%                 ║
║ [◇] DieCut                 [  —  ] absent                         ║
╠═══════════════════════════════════════════════════════════════════╣
║ Process TAC: N/A (no DeviceCMYK components) · limit 300%          ║
║ Object OP: Fill [Mixed ▾] Stroke [Preserve ▾] OPM [Preserve ▾]    ║
║ [Reset]                    [Preview] [Apply] [Cancel]            ║
╚═══════════════════════════════════════════════════════════════════╝
```

Use semantic theme surfaces, contrast-checked muted/alert states and actual
ink swatches unaffected by UI chrome. These two wireframes show different
example source colours, **not** theme-dependent data changes. A mixed value
is text, not a computed average. Show an **active-profile TAC warning** when
the sum of genuine process C/M/Y/K components exceeds its configured limit;
for spot-only/ambiguous DeviceN process mapping show `N/A`, not the alternate
CMYK sum. Even when below limit, spot inks are additional plates and not
included in process TAC.

## Editing semantics

- Paint target: Fill, Stroke, Both. Both applies only to applicable channels
  and displays channel-specific mixed/unavailable counts; cannot invent a
  stroke on a fill-only object. A conflicting mixed selection requires an
  explicit user choice before any field is changed.
- Mode: **No colour** removes/turns off the relevant paint only if paint
  semantics can be preserved; it is *not* 0% tint. **Solid** edits original
  numeric components. Gradient and Pattern are labeled future unsupported
  placeholders, disabled without queuing an edit.
- Tint uses keyboard-friendly validated numeric entry 0–100% (fractional
  precision per approved specification), no sliders. Changing a component
  must retain source Separation/DeviceN resource identity; unavailable rows
  cannot be turned into new inks unless a separately qualified resource
  creation path exists.
- **Per-ink overprint:** display one read-only plate-behavior cell per ink by
  default. Individual checkbox editing stays disabled pending the M2
  feasibility gate. PDF has no native per-ink OP Boolean; do not let a
  checkbox imply one. If later proven, label the actual operation and exact
  scope with explicit knockout/overprint semantics.
- **Object-level overprint:** Fill Preserve/On/Off and Stroke
  Preserve/On/Off. **One shared graphics-state OPM:** Preserve/0/1, not
  separate fill/stroke selectors. Preserve is the no-op default, not the
  object's displayed effective value. `Mixed`, `Unknown`, `Absent` and
  `Unsupported` are distinct status labels.
- Live swatch reflects pending components with an approximate/profiled RGB
  proof label and updates on numeric entry. For example, a CMYK edit at
  325% against a 300% active limit shows `TAC 325% / 300% — warning`
  beside the swatch without silently clamping tints. Existing process ICC display
  profile and separation preview should be reused where applicable; spot
  swatch is approximate. A swatch must never be used as an exact printed ink
  value or as RGB-to-spot conversion.
- Eyedropper enters an explicit **pick object** mode, samples its original
  fill/stroke colour space and tints (not screen pixels), reports source
  page/type/name and cancels on Escape. Copy only when component/colorant
  identity is compatible; otherwise report incompatibility without changing
  pending values. Never silently turn a spot into CMYK.
- Reset restores opening values and clears pending edits *in this dialog*.
  Preview produces a temporary Before/After PDF and separation views only
  after safety checks; Apply queues a validated selected-object edit (or
  proceeds to new-file-only Save As per approved flow), never writes source.
  Cancel discards dialog changes. Disable Preview/Apply if identity,
  components or resource compatibility is unknown; report reasons.

## Selection states and interaction

| State | Display and behavior |
|---|---|
| No document / no selection | Toolbar hidden/disabled, no stale values. |
| Single supported object | Actual channel/component values, effective OP/OPM and eligible edits. |
| Multiple objects with equal values | Common value plus selected/applicable count. |
| Mixed values or color spaces | **Mixed** per field; no averages or silent conversion; explicit batch assignment only after eligibility preview. |
| Channel absent vs present at zero | `Absent` is not `0%`; no field for absent ink. |
| Some targets unsupported | `N editable / M unavailable`, reasons visible before Apply; preferably all-or-nothing by default. |
| Truncated/stale scan, After view, or busy | Editing disabled until a complete current Before-document selection is established. |

The selection count and type remain stable when hover moves. Preserve
keyboard order, accessible names for exact ink names, units, OP status and
mixed state, and non-colour status icons.

## Three distinct commands

1. **Replace matching colour…**: existing value-based `Edit > Replace color`
   semantics; select page/document scope; matching colours elsewhere change.
   Keep its name/action wiring until separately approved wording changes.
2. **Edit selected objects…**: new exact object-scoped operation opening the
   Ink Colour Editor only when operator identity and resources are safe.
   Identical colours on unselected objects must remain untouched.
3. **Overprint-only fix-up…**: separate document-wide batch operation, not
   selected-object editing, no colour/geometry mutation. Fill OP
   Preserve/On/Off, Stroke OP Preserve/On/Off, **one shared OPM**
   Preserve/0/1; per-ink checkboxes unavailable. Preview eligible, already
   correct, unsupported and skipped counts before new-file-only Save As.

Pending edits retain source generation/page/operator locator and are
invalidated on stale selection, preview revision or source change. Reopen
and verify saved output; existing destination and source overwrite are
rejected. Separation plates, not only composite appearance, determine
overprint acceptance.
