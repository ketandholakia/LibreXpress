# QR-0 reconciliation corrections discovered during QR-1 review

The QR-0 commit `955a1ca` is preserved as history, but several statements in
its authored documents were stronger than their evidence:

- Supplied `review.md` explicitly discusses OE-3A/SpotTintReplacement. The
  assertion that its ZIP lacks OE-3A/OE-3B files was not established by a
  ZIP comparison and is withdrawn. The authoritative starting HEAD is
  still verified `b2bb143`; line numbers and each proposed hunk must be
  checked against that tree independently. Likewise, "does not apply
  cleanly" was not demonstrated by a dry-run and is not a proven patch fact.
- The supplied review does not itself claim de78aae/7aaeacb as its latest
  checkpoint; that historical baseline came from task context, not the
  reviewer. Do not attribute that discrepancy to the review author.
- QR-0's C1 probe's `mutual` and `nested` builders route to the same
  self-cycle. Those three crash exits confirm the self-cycle defect, not
  three structurally distinct inputs. Permanent QR-1 tests correct this.
- "No AGENTS.md anywhere" was too broad: none was found in the checkout
  or checked ancestors. No statement about all machine directories is intended.
- Most H/M/Low classifications in the QR-0 register are static-review
  assessments, not runtime reproductions. Only C1 had baseline execution
  evidence. QR-1 adds explicit production-path regressions for its own
  scope; it does not qualify later milestones.
- QR-0 lacked the requested risk register and regression matrix. They
  are added during QR-1 rather than represented as having existed earlier.
- The Low region-clamp finding is real: x0 at the far page edge yields
  lower bound `pageWidth + .001` greater than upper `pageWidth`. The old
  register's "currently safe" parenthetical was incorrect.

These corrections supersede conflicting wording in the earlier plan,
register and patch audit. No supplied review text is edited; only
`FIXES.md` receives the requested H2→H5 editorial correction with a notice.
