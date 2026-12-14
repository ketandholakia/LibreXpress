# OE-3A spot tint replacement report

**Disposition: stopped at Stage A (NO-GO).** The spot tint changed from
100% to 65% on eligible direct page artwork, but it also changed on an excluded
Form that inherited the same page graphics state. Both plate samples dropped
from 255 to 165. The source PDF and the decoded Form stream were unchanged.

See the [feasibility report](OE3A_SPOT_TINT_FEASIBILITY.md) for the fixture,
reproduction, numerical checks and evidence paths.

The owner visually accepted OE-3 and authorized OE-3A. OE-3A did not reach
production implementation, UI integration, staged-publication qualification
or owner visual acceptance. Special inks, zero and fractional UI input,
and the production regression matrix were not qualified. OE-4 was not started.

The existing local Release suite passed **39/39** in a serial CTest run,
including the render golden target. The approved `testdata/golden/render_hashes.txt`
SHA-256 remains `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
The baseline run is recorded in `spikes/evidence/oe3a_spot_tint_replacement/local_ctest.log`.
