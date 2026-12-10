# Phase 7 Acceptance Matrix (Stage C)

Status: **Conditional Acceptance for Integration** (all automated gates pass; real-desktop & screen-reader QA pending).

| Area | Criterion | Test / Reproduction | Actual Result | Status |
|---|---|---|---|---|
| **Document lifecycle** | Open, reload, replace, same-filename reopen, invalid/missing PDF, multi-page, close during scan | `phase7_7_integration_test`, `phase7_8_acceptance_test`, `image_inventory_test` | Stale generations rejected; `cancelAndWait()` joins workers cleanly | **Pass** |
| **Image inspection** | Embedded XObject, inline, unknown identity, reuse across pages/forms, identical pixels, current/all/empty/partial/failed | `image_identity_test`, `image_inventory_test`, `images_panel_test` | Verified keys, dispositions, and partial-inventory labels | **Pass** |
| **Metadata** | Dimensions, colour space, BPC, components, filter chains, masks/stencils, sizes, interpolation, unsupported/malformed | `image_metadata_test`, `phase7_8_acceptance_test` | Five-state `Meta<T>` preserved; no `-1 bpc` or fake `None` | **Pass** |
| **Geometry** | Rotation, mirroring, non-uniform scale, shear, CropBox, page rotation, UserUnit, singular/near-singular/invalid | `image_inspection_test` (4,110 cases), `phase7_7_integration_test` | Stable double-precision SVD; UserUnit not double-applied | **Pass** |
| **Preflight** | Colour/Gray/1-bit thresholds, worst-direction PPI, boundary, optional rules (disabled by default), profile persistence, Before/After | `image_preflight_test` (90 checks), `phase7_8_acceptance_test` | Approved shear diffs only; `limitEdited` syncs Images panel | **Pass** |
| **Images panel** | Resource/Placement views, numeric sort, search, 10 filters, properties, summary, progress, cancel, scope, unknown indicators | `images_panel_test` (57 checks), `phase7_8_acceptance_test` | Sub-2ms sort/filter on 5,100 rows; clear unknown labels | **Pass** |
| **Selection & navigation** | Panel↔canvas sync, cross-page, Prev/Next placement, Reveal, Zoom, sorted/filtered activation, non-selectable, clearing, 4-corner/approx highlights | `phase7_7_integration_test` (57 checks) | `PlacementLocator` rejects stale IDs; no fabricated object IDs | **Pass** |
| **Preview** | Original vs After vs Live Preview, rapid switching, preview refresh, failed preview, same xref across versions | `phase7_7_integration_test`, `segmented_control_test` | Version/revision routing & cache invalidation verified | **Pass** |
| **Concurrency & packaging** | JPX concurrency, 23 golden hashes, scanner equivalence, fresh checkout, Windows package | `phase7_4_jpx_repro.py` (10/10), `render_golden_test`, `scanner_equivalence_test`, `cleancheck` (23/23), `package_windows.bat` | 0 crashes, 23/23 golden hashes unchanged, clean package | **Pass** |
| **Desktop & screen reader** | Native window rendering, drag-docking, multi-DPI scaling, Narrator/NVDA | Manual desktop checklist (`PHASE7_INTEGRATION_PLAN.md`) | Automated offscreen checks pass; live desktop QA not yet run | **Pending** |
