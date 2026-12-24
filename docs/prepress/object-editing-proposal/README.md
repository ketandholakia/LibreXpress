# Selected-object editing proposal

**Status: planning only — owner approval required before any implementation.**

This package proposes a persistent selected-object properties toolbar, selection-aware
Replace Color, fill/stroke overprint editing, and an overprint-only document fix-up.
It does not authorize production changes and is separate from the Phase 8.5 EPS/PS
investigation gate. No EPS/PostScript scope is included.

## Documents

- [Feasibility and architecture](FEASIBILITY.md) — repository audit, MuPDF 1.28.7
  capabilities, safe-rewrite approach, unsupported cases, recommendation.
- [UI proposal and wireframes](UI_PROPOSAL.md) — selection states, mixed values,
  persistent toolbar behavior, and Replace Color semantics.
- [Verification plan and milestones](VERIFICATION.md) — fixtures, ink-plane checks,
  test gates, risks, and GO/NO-GO criteria.

## Audited baseline

- Repository: `phase8-print-export`, HEAD `f59ba6ad721e186fefe761c98995a6d704eaef0c`;
  stable `main`: `60862ce5d03df3cbc061fe5349f06e6e8db1b055`.
- The working tree was clean at audit start. This package is the only proposed
  change; no application or production code was changed.
- MuPDF source at `C:\src\mupdf` identifies itself as **1.28.7**
  (`include/mupdf/fitz/version.h`).
- The owner-supervised Phase 8.4C QA2 session and files were not interacted with.

## Decision requested

Approve or reject the proposed feasibility spike and its scope. Until approval, do
not begin implementation, alter QA2, touch other worktrees, or begin EPS/PostScript
work.
