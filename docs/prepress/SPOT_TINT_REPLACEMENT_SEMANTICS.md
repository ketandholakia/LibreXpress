# Same-Separation spot tint replacement

**Proposed capability; unavailable.** OE-3A stopped at the
[Stage A feasibility gate](OE3A_SPOT_TINT_FEASIBILITY.md). The existing
Replace Matching Colour dialog offers the documented
[DeviceCMYK replacement](COLOUR_REPLACEMENT_SEMANTICS.md), and the separate
legacy spot conversion command retains its existing behaviour.

The OE-3A acceptance boundary was document-wide replacement of a tint of
one exact, unambiguous Separation definition in eligible page-content fill
and stroke paints, including combined paints and qualified direct text.
The destination was a locale-aware 0–100% tint on the same definition.
The original colourant, alternate, tint transform and graphics state must
survive, including when the destination is 0%. Matching requires the
qualified definition as well as the tint; an alternate colour or a same-name
definition with a different transform is insufficient.

Forms, annotations, patterns, shadings, Type 3 glyph programs, images and
masks are outside this scope. An excluded object that uses an inherited tint
must keep its rendered paint as well as its stream. `/All`, `/None`, DeviceN,
new inks, spot substitution and current-page-only replacement were outside
the OE-3A scope.
