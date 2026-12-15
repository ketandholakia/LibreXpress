# QR-3 — Graphics-State Audit and Baseline Reproduction

Date: 2026-12-15  
Branch: `quality/core-print-remediation`  
Baseline HEAD: `f747282eef3c362938bd631113a832fb4aba5afd`

## 1. Baseline Findings Audit

| Finding | Location | Baseline Behavior | Status |
|---|---|---|---|
| **H1** | `core/Fixups.cpp:682-689`, `core/Preflight.cpp:303` | `gsOn` sets `/OP true /op true` without `/OPM 1`. 100% K DeviceCMYK text over CMY background still knocks out Cyan/Magenta/Yellow plates (0% C under black text). `Preflight.cpp` only checks `!o.overprint` and ignores `opm`, so `black-text-no-overprint` disappears despite broken press output. | **Confirmed & Reproduced** |
| **H2** | `core/Fixups.cpp:615-639` (`paint`) | `paint()` emits `q ... Q` *after* MuPDF's buffer processor has already emitted `m/l/c/re` and `W`/`W*`. Output contains `... W q /PdffixOPon gs f Q` (illegal operator sequence inside path object; `W` clip is trapped inside `q..Q` and discarded at `Q`), causing subsequent objects to lose the clip. | **Confirmed & Reproduced** |
| **H3** | `core/Fixups.cpp:437-446`, `733` (`recurse=1`) | `resetProcessor` resets `State{}` to defaults on every Form XObject entry. Forms inheriting caller color/overprint/OPM or shared Forms invoked under different states are misclassified or rewritten with assumed defaults. | **Confirmed & Reproduced** |
| **M5** | `core/Fixups.cpp:665-670` | `op_G`, `op_RG`, `op_sc_pattern`, `op_SC_pattern`, `op_sc_shade`, `op_SC_shade` are not hooked. After `/Die CS 1 SC`, a subsequent `0 G` or `0 0 0 RG` stroke fails to clear `dieStroke`/`dieStrokeSpace` and is erroneously overprinted as a dieline. | **Confirmed & Reproduced** |
| **M6** | `core/Fixups.cpp:476-481, 564-586, 682-689` | (a) `gsOn` sets both `/OP` and `/op`, enabling stroke overprint when fixing black-text fill overprint (`2 Tr`). (b) `fillCs`/`fillColor` does not detect `/DeviceCMYK cs 0 0 0 1 sc` as `blackFill`, causing `previewFixups` vs `applyFixups` mismatch. | **Confirmed & Reproduced** |
| **M8** | `core/Fixups.cpp:696-711` | `recolor()` renames `/Separation` colorant without checking whether the destination spot name already exists in the document with a conflicting alternate color space or tint-transform function. | **Confirmed & Reproduced** |
