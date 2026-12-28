# Colour Editing Eligibility Matrix (OE-5B)

This matrix summarizes the page-level, object-level, and apply-time admission rules after OE-5B-R1.

| Context / Resource / Object | Colour Replacement | Overprint / OPM Editing | Admission / Restriction Source |
|---|---|---|---|
| Ordinary explicit `DeviceCMYK` Path or Text on a clean page | Admitted | Admitted | `ObjectScanner::checkCmykAdmission` (empty restrictions); `InkComponentModel`; `ColorReplace::checkReplacementResources` |
| Page with unrelated `/ColorSpace` entries (`Lab`, `Indexed`, `CalRGB`, `CalGray`, valid `ICCBased`), `/DefaultRGB`, `/DefaultGray`, Forms, soft-mask `SMask/G`, Type 3 fonts, or `/Annots /AP` | Admitted for unrelated explicit `DeviceCMYK` | Admitted for unrelated explicit `DeviceCMYK` | `checkCmykResourceAmbiguity` checks only actual CMYK substitution hazards; `retainSpotPageResources` preserves all 7 page resource categories |
| Page with `/DefaultCMYK /DeviceCMYK` (self-referential) | Admitted | Admitted | `resolvesToDeviceCmyk` in `ObjectScanner.cpp` & `ColorReplace.cpp` |
| Page with `/DefaultCMYK` set to a loadable 4-component `ICCBased` profile, no other ICC CMYK space | Admitted (operands stay DeviceCMYK under that profile) | Admitted | `isIccCmyk` in `ObjectScanner.cpp`, `checkReplacementResources` |
| The same, plus another ICC CMYK colour space on the page | **Restricted** (the two cannot be told apart) | Admitted | `hasNamedIccCmyk` in `ObjectScanner.cpp` |
| Page with `/DefaultCMYK` substituting another space (e.g. `/DeviceRGB`) | **Restricted** | **Admitted** (overprint-only, `changeColor = false`) | `colourRestriction`: `"The page DefaultCMYK resource substitutes DeviceCMYK; colour replacement is restricted."` |
| Page with broken 4-component `ICCBased` CMYK resource falling back to device values | **Restricted** | **Admitted** (overprint-only, `changeColor = false`) | `colourRestriction`: `"An ICCBased CMYK resource falls back to device values; the sampled colour is ambiguous."` |
| `ICCBased` CMYK object (valid profile) | **Blocked** (unavailable as `DeviceCMYK` sample) | **Blocked** (not `DeviceCMYK` or `Separation`) | `InkComponentModel` observes `ObservedSpaceClass::ICCBased`; dialog shows `"This paint is unavailable as a DeviceCMYK match sample."` |
| `Separation` spot tint (Form-free vector/ordinary-font PDF, single selected colourant) | Admitted (OE-3A/OE-3B spot tint) | Admitted (when `overprintAllowed`) | `inspectSpotTintEligibility` (`SPOT_TINT_REPLACEMENT_SEMANTICS.md`) |
| `Type 3` glyph text | **Blocked** | **Blocked** | `InkComponentModel` classifies `o.type3Font` as `ObservedSpaceClass::Unsupported` |
| Pattern tile child callbacks, Images, Masks, Shadings | **Blocked** | **Blocked** | `InkComponentModel` classifies `o.inPatternTile` and non-Path/Text as `ObservedSpaceClass::Unsupported` |
| Unqualified scan (`qualifyCmykReplacementSample == false`) | **Restricted** | **Restricted** | `CmykReplacementAdmission` defaults both restrictions to non-empty |
| `ExtGState` with `/op` and `/OP` + `b*` / multi-`Tj` `BT..ET` with `OPM=1` | Admitted | Admitted | `Oe5aProcessor` (`sawFillOpInGs`, `oe5aEndTextOverride`) & `verifyOe5aObjects` (`OE5B_R2_OVERPRINT_CORRECTION_REPORT.md`) |
