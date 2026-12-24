# QR-3B — Image Placement Navigation Regression Closure Report

## 1. Baseline and Commits

- **Branch:** `quality/core-print-remediation`
- **Starting HEAD (QR-3A):** `9fcefa5`
- **Qualified QR-3B implementation commit:** `bbb68948cc79218f2e0e3f52d0787e8340193069` (`bbb6894`)
- **Local Release build:** `D:\ketan\github\pdffix_quality_deps\release`
- **Local `LibreXpress.exe` SHA-256:** `050DA95472BE6BA97386FB64B0C69F0D72BEE3B40C4F4857326490A493BF69B3`
- **Fresh detached checkout:** `D:\ketan\github\pdffix_quality_deps\qr3b_fresh_source` (`bbb6894`) -> `D:\ketan\github\pdffix_quality_deps\qr3b_fresh_build`
- **Fresh `LibreXpress.exe` SHA-256:** `13C13E027C1DD3BA7B04B802316150F379BBFDCBD7FC63F701E59A035E664726`
- **Approved golden-reference SHA-256 (unchanged):** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`

---

## 2. Root-Cause Analysis & State-Transition Diagnostics

### Owner Failure Log (`owner_qr3a_final_ctest.log`)
During QR-3A fresh-checkout serial CTest (47/48), `#40 phase7_7_integration_test` failed 4 of 55 checks:
- Line 304 (`check #37`): `panel->nextPlacementButton()->isEnabled()`
- Line 306 (`check #38`): `waitFor([&] { return win.activeImageLocatorForTest().isValid(); }, 15000)`
- Line 307 (`check #39`): `panel->prevPlacementButton()->isEnabled()`
- Line 309 (`check #40`): `waitFor([&] { return win.activeImageLocatorForTest().isValid(); }, 15000)`

Additionally, in `qr3a/fresh_ctest.log`, line 326 (`check #42`: `view->imageHighlights().size() == 1`) failed under load.

### Root Cause
1. **Production async render / `Resources` selection race (`app/MainWindow.cpp::onRenderFinished`):**
   - In Section 3f, activating a non-selectable observation on another page (`obsNonSel->pageIndex != pageIndex_`) clears `selected_`, sets `activeImageLocator_ = {}`, and triggers `pageSpin_->setValue(obsNonSel->pageIndex + 1)` -> async `renderCurrentPage()` (`busy_ = true`).
   - Section 3f previously only called `settle(40)` without waiting for `!win.engineBusyForTest()`.
   - When Section 3g switched to `ImagesInventoryModel::ViewMode::Resources` and selected `reusedResourceRow` (`nextPlacementButton_` enabled), the delayed `onRenderFinished()` from Section 3f completed during `settle(20)` with `selected_.empty()`.
   - `onRenderFinished()` called `updateSelectionUi()` (with `syncingImagePanel_ == false`), which executed `imagesPanel_->clearImageSelection()`, wiping the active `Resources` table selection, resetting `activeResourcePlacementIdx_ = -1`, and disabling `nextPlacementButton_` right before check #37. Checks #38–#40 cascaded directly from `nextPlacementButton_` being disabled.
2. **Test synchronization gaps (`app/tests/phase7_7_integration_test.cpp`):**
   - `openPath` / `setScopeWholeDocument` `waitFor` loops did not check `!win.engineBusyForTest()`.
   - Section 3f used `settle(40)` instead of waiting for `!win.engineBusyForTest() && win.currentPageIndexForTest() == obsNonSel->pageIndex`.
   - Section 4 (`phase7_5_shear.pdf`) used `settle(30)` after `placementActivated` instead of `waitFor([&] { return view->imageHighlights().size() == 1; }, 15000)`.

---

## 3. Minimal Fix & Changed-File Inventory

- **`app/MainWindow.cpp` (`onRenderFinished`, line 1497):**
  - Preserves an active `ImagesInventoryModel::ViewMode::Resources` selection across `onRenderFinished()` when `selected_.empty() && !pendingImageLocator_.isValid()`, while continuing to clear `Placements` selections on page changes and continuing to clear both modes on explicit canvas clicks outside `onRenderFinished()`.
- **`app/tests/phase7_7_integration_test.cpp`:**
  - Synchronized `openPath`, `setScopeWholeDocument`, Section 3f, and Section 4 on `!win.engineBusyForTest()` and `view->imageHighlights().size() == 1`.
  - Added **Section 3h (QR-3B deterministic regression)**: intentionally triggers a cross-page non-selectable observation render, immediately switches to `Resources` mode and selects `reusedResourceRow` *before* the render finishes, waits for `!win.engineBusyForTest()`, and verifies that selection, `nextPlacementButton()->isEnabled()`, and `activeImageLocatorForTest().isValid()` remain intact.

---

## 4. Before/After Reproduction & 10x Stability Results

- **Unpatched `MainWindow.cpp` + Section 3h regression (`repro_unpatched_regression.log`):**
  - **FAILED** deterministically (61 checks, 3 failures: `hasSelection()`, `nextPlacementButton()->isEnabled()`, and `activeImageLocatorForTest().isValid()`), proving the new regression detects the original defect.
- **Patched `MainWindow.cpp` + 10 consecutive runs (`repeated_10_runs.log`):**
  - **10/10 PASSED** (2.99 s – 5.69 s per run, 0 failures).

---

## 5. Complete Qualification Results

- **Local Release build (`local_build.log`):** PASS (21/21 incremental targets).
- **Local serial CTest (`local_ctest.log`):** **48/48 PASSED** (359.30 s; `#40 phase7_7_integration_test` PASSED in 7.81 s).
- **Local goldens (`local_goldens.log`):** 23/23 PASSED; golden SHA-256 unchanged (`8FB4953F...`).
- **Local scanner equivalence (`local_scanner.log`):** 10,634 checks, 0 failures.
- **Local JPX concurrency (`local_jpx.log`):** 41 child runs, 0 crashes/abnormal terminations.
- **Fresh detached Release build (`fresh_build.log`):** PASS (275/275 targets).
- **Fresh serial CTest (`fresh_ctest.log`):** **48/48 PASSED** (371.22 s; `#40 phase7_7_integration_test` PASSED in 8.79 s).
- **Fresh goldens (`fresh_goldens.log`):** 23/23 PASSED; golden SHA-256 unchanged (`8FB4953F...`).
- **Fresh scanner equivalence (`fresh_scanner.log`):** 10,634 checks, 0 failures.

---

## 6. Remaining QR-7 Risks & Recommendation

- **Remaining QR-7 Risks:**
  - Broader GUI-thread engine mutex contention (H10) and app-layer responsiveness/cancellation improvements (M12–M17, M20) remain scheduled for QR-7.
- **Recommendation:** **GO** for QR-3/QR-3A/QR-3B owner acceptance. Stop here prior to QR-4 authorization.
