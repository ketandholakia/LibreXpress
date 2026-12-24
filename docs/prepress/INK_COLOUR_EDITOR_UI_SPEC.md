# Ink Colour Editor — Qt6 interaction and wireframe spec

**OE-1/OE-1A and read-only OE-2 are implemented on the dedicated track;
remaining editor wireframes are design only.**
`OBJECT_PROPERTIES_AND_INK_MANAGEMENT_PLAN.md` owns
capability gates. In particular the proposed colour replacement is
**colour-value scoped**, not selected-object scoped. All OE-1/OE-2
properties are read-only. The wireframe labels are semantic; `[swatch]`
is not a promise of accurate printed colour. UI chrome uses
`ThemeManager::tokens()`; actual soft-proof swatches use the existing
ICC-managed `CmykDisplay`, never theme accent colours or the current
naive CMYK→RGB dialog multiplication.

The owner visually accepted the OE-3 Process CMYK dialog. OE-3A adds a Spot
tint mode for a qualified ordinary Separation sample in a Form-free vector
PDF. An unsupported sample still shows its ink and tint, with Apply disabled
and a precise reason. See [spot tint semantics](SPOT_TINT_REPLACEMENT_SEMANTICS.md).

## OE-1 — historical toolbar design (superseded by OE-1A)

**Historical record.** The owner requested removal of this top bar because
showing/hiding it changed the PDF canvas viewing area. The interaction
requirements below remain useful, but the host is now the dockable
Properties sidebar described in OE-1A. The old wireframes are kept so the
design history is explicit; no competing properties UI remains.

**Light** (`surface`, `border`, `text`, `textMuted`, `focusRing`):

```text
┌─ Object properties · 2 selected ───────────────────────────────────────────┐
│ Mixed types │ Selection bounds: X 12.40 Y 8.00 W 92.30 H 44.10 [mm ▾]    │
│ Fill [■] Mixed  Stroke [□] —  Width —  Opacity Mixed  [More properties ▾] │
└─────────────────────────────── PDF canvas ─────────────────────────────────┘
More: Fill OP Unknown · Stroke OP Unknown · Shared OPM Unavailable
      Blend mode Unavailable · Image X/Y PPI — · Image colour space —
```

**Dark** (`surfaceAlt`, `borderStrong`, `text`, `textMuted`, `focusRing`):

```text
╔═ Object properties · 1 image ═════════════════════════════════════════════╗
║ X 22.0  Y 18.0  W 70.0  H 51.0 [mm ▾]   Effective PPI 196 × 184      ║
║ Image colour space: ICCBased CMYK  Fill —  Stroke —  Opacity 100%       ║
║ More: Fill OP — · Stroke OP — · Shared OPM Unknown · Blend Unavailable  ║
╚═══════════════════════════════ PDF canvas ════════════════════════════════╝
```

The exact UI fields are: selection count, type, X/Y/W/H, units, fill
and stroke swatches, width, separate fill/stroke OP, shared OPM, opacity,
blend mode (if actually available), and image effective X/Y PPI and
colour-space metadata. `—` means not applicable; `Unknown` means source
not established; `Mixed` means selected known values differ. Never derive
separate fill/stroke OP from `PageObject::overprint`. If no selection,
show `No object selected`; stale scan shows `Selection changed — refresh`
and no old values. In single selection, coordinate origin is crop-box
top-left, page points converted for display; multiselection uses explicitly
labelled union bounds. At narrow widths fold optional fields into the
labelled **More properties** popover or a second row; keep canvas usable.
Do not alter Alt hover or Objects panel.

## OE-1A — dockable Properties sidebar (owner-requested revision)

Read-only, compact, collapsible and scrollable. Right-aligned selectable
values; no horizontal scrollbar at 260/300/360/400 px. The dock can float,
tab, resize and persist, but selection never opens/raises/tab-switches it.

**Light / Dark** (`surface`, `surfaceAlt`, `border`, `text`, `textMuted`,
`focusRing`):

```text
┌─ Properties ──────────────────────────[×]─┐
│ 2 selected · Vector path, Image        [x] │
│ ▾ Geometry                                 │
│    X                12.40 mm               │
│    Y                 8.00 mm               │
│    Width            92.30 mm               │
│    Height           44.10 mm               │
│    Bounds        Combined selection        │
│    Units            [mm ▾]                 │
│ ▾ Fill                                     │
│    Status / Colour space / Components      │
│    Display swatch         [ICC swatch]     │
│ ▾ Stroke                                   │
│    Status / Colour space / Components      │
│    Width             0.25 mm               │
│ ▾ Overprint                                │
│    Fill OP          On                     │
│    Stroke OP        Off                    │
│    OPM              1                      │
│ ▾ Appearance                               │
│    Opacity          100.0%                 │
│    Blend mode       Unknown                │
│ ▾ Image                                    │
│    Pixel size       640 × 480 px           │
│    Effective PPI X  300.0 ppi              │
│    Effective PPI Y  280.0 ppi              │
│    Colour space     ICCBased CMYK          │
│    Bits/component   8 bit                  │
└────────────────────────────────────────────┘
```

Empty state: `Select an object to inspect its properties.` No values are
fabricated. `Known`, `Mixed`, `Unknown` and `Not applicable` are distinct;
`On`/`Off` are shown only for a known observed channel. The image section
is informational and hidden for non-image selections. Geometry is the
clipped scanner paint bound in display page-space points from the rotated
CropBox top-left (Y down), converted only at presentation; never reapply
CropBox, rotation or `/UserUnit`. The shared OPM is not split by channel.
Blend mode stays `Unknown` because the scanner does not establish it.
Swatches are ICC display previews, not printing ink values. The reserved
`inkInspectorSlot` is empty in OE-1A and is the OE-2 extension point.

## OE-2 — compact ink component inspector

**OE-2 implementation contract (owner authorized after OE-1A visual
acceptance):** use the existing Properties scroll area and collapsible
Ink Components section, not a new dock or top bar. Fill/Stroke selects
independent scanner observations. Show all available inks uses only the
cached current-page rendered inventory and labels it as possibly partial,
not document-wide. Tint rows are read-only. Exact full names and mapping
identities remain accessible in tooltips when elided.

The historical source-oriented wireframes below are qualified by
`INK_COMPONENT_INSPECTION_SEMANTICS.md`: production metadata establishes
**observed callback components**, not original PDF resource/operator
identity. Process sum requires four valid unambiguous process components;
spots/technical inks/alternates do not contribute. It is not final page
TAC. Individual identification swatches and tint-dependent ICC paint
preview are separately labelled. Unknown, Unsupported, Absent, Zero,
Mixed and Mixed presence are not interchangeable. There are no per-ink
OP checkboxes, editable tints, Apply or replacement actions.

Implementation and automated qualification are recorded in
`OE2_INK_COMPONENT_INSPECTOR_REPORT.md`. The owner visually accepted OE-2
and separately authorized OE-3.

**Light:**

```text
┌─ Ink components  [Fill] [Stroke] ──────────────────────────────────────────┐
│ Source: DeviceCMYK · original PDF values      Preview [■] ICC soft proof │
│ [■] Cyan          0.0%   zero tint                                [info] │
│ [■] Magenta      32.5%                                            [info] │
│ [■] Yellow        0.0%   zero tint                                [info] │
│ [■] Black        95.0%                                            [info] │
│ Process TAC 127.5% · Fill OP Unknown · Shared OPM Unknown                 │
└───────────────────────────────────────────────────────────────────────────┘
```

**Dark:**

```text
╔═ Ink components  [Fill] [Stroke] ════════════════════════════════════════╗
║ Source: Separation · /Varnish      Preview [■] ICC soft proof / unknown ║
║ [■] Varnish        0.0%   present, zero tint  · exact document ink name  ║
║ Cyan — absent · Magenta — absent · Yellow — absent · Black — absent      ║
║ Process TAC — · Effective OP Unknown · Shared OPM Unknown               ║
╚═══════════════════════════════════════════════════════════════════════════╝
```

Rows show each **actual source component** and original percentage (not
`ObjColor::cmyk` alternate for a spot); CMYK rows only when genuinely
present in the object's colour space. Separation/DeviceN ink names must
be displayed verbatim, including White/varnish/technical names; do not
silently classify them by hue. DeviceN can be labelled `read-only,
unsupported edit`. Distinguish `0.0%` present, `—` absent, `Mixed`,
`Unknown`, and `Unsupported colour space`. For mixed selections, show a
common row only when exact ink identity/colour space is shared; otherwise
say `Mixed sources` instead of inventing a flattened CMYK mixture.
`InkSample::tac` is raster/pixel coverage and must not be shown as an
object's source TAC; object TAC is sum of original DeviceCMYK components
only. Effective OP and shared OPM remain Unknown until a validated
graphics-state observer supplies them. **No per-ink OP checkbox**; the
PDF model does not expose per-colorant OP booleans.

## OE-3 — Replace Matching Colour

Open the existing Edit command (`Ctrl+R`) or the action in Properties →
Ink Components with a selection on Before. The dialog identifies the
selected fill or stroke as a **sample**. When both are available the
chooser starts unset. Mixed samples do not produce averaged values;
choose a uniform channel or reselect one object. There is no picker mode.

The top warning reads “Replaces matching colours within the selected
scope. Other objects using the matching colour may also change.” Show
source and replacement proof swatches, Cyan/Magenta/Yellow/Black numeric
columns, and read-only unsupported components and cached current-page
ink names. The table preserves exact names in tooltips. Present zero and
absent are visibly distinct. Scope is document-wide page content, both
fill and stroke. The UI explains why current-page replacement is
unavailable. Show the component-wise tolerance, nominal process sum and
profile limit, plus Preserve for OP and OPM.

Scrollable content keeps the Reset, Cancel and **Apply rule**
footer reachable. Reset restores the opening draft; Cancel simply
closes it. Apply creates one in-memory rule. Use existing Before/After
for an asynchronous pending-rule preview, then **Save with replacements
as…** to write a verified new file. Use app theme tokens and do not make
swatch colour the only indicator of any state. Detailed separation
difference reporting is gated to OE-4.

## OE-5 — overprint-only fix-up (disabled feasibility concept)

**Light:**

```text
┌─ Overprint-only fix-up · feasibility, not available ──────────────────────┐
│ Scope: Entire document (proposal) · Eligible / skipped: Not qualified   │
│ Fill OP [Preserve ▾]   Stroke OP [Preserve ▾]   Shared OPM [Preserve ▾]  │
│ Values: Fill Preserve / On / Off · Stroke Preserve / On / Off           │
│ Shared OPM Preserve / 0 / 1   [Preview disabled] [Save As disabled]      │
└───────────────────────────────────────────────────────────────────────────┘
```

**Dark:**

```text
╔═ Overprint-only fix-up · feasibility, not available ═════════════════════╗
║ Fill OP [Preserve ▾]  Stroke OP [Preserve ▾]  Shared OPM [Preserve ▾]   ║
║ Inherited state / Forms / unsupported content: not qualified            ║
║ Expected process + spot plate changes: Unknown                          ║
║ [Preview disabled] [Save As disabled] [Close]                            ║
╚══════════════════════════════════════════════════════════════════════════╝
```

`Preserve` means leave the inherited effective value alone, **not**
write Off/0. `/OP` also changes fill; stroke On/Off cannot safely be
encoded in isolation without proving restoration of fill `/op`. OPM is
shared. No controls become actionable without a separate owner-approved
feasibility/plate gate; existing black-text/dieline fix-ups are not a
generic substitute.

## Theme, keyboard and workspace contract

Semantic theme tokens govern surfaces, borders, text, muted/disabled,
warning, focus and preview banner in both Light/Dark; plate/swatch pixels
remain outside theme substitution. Add text labels and accessible
descriptions to every swatch/ink state; never communicate zero, absent
or unsupported by colour alone. Logical Tab/Shift-Tab order follows
header → tabs → rows → scope → numeric fields → actions; arrow keys
change tabs/combos, Escape closes dialogs/popovers without altering the
document, Enter never triggers a disabled/unverified Apply. Focus ring
visible against both themes; use locale-aware numbers, tooltip for
truncated ink names, translation-friendly width, Qt DPI scaling, and
screen-reader announcements of stale selection/preview rejection.
Persistent toolbar neither floats over nor resizes the page unpredictably
on hover; narrow layouts wrap or use a popover, never clip actions.
