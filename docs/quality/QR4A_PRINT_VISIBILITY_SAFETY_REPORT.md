# QR-4A: Print Visibility Safety and Qualification Closure Report

**Branch:** `quality/core-print-remediation`  
**Starting HEAD:** `3f87a31` (QR-4 docs; QR-4 implementation `5214e5a`)  
**QR-4A Implementation Commit:** `8f8c42f` (`8f8c42f0e21aec3da74ac2157482ef126c8c12a6`)  
**Approved Golden SHA-256:** `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` (unchanged)  
**Local Executable:** `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe` (`SHA256: 638765B2AE83C9CBA64FF35ACBDC87FB1B93871C85E36E62C83C978E6434CABA`)  
**Fresh Detached Executable:** `D:\ketan\github\pdffix_quality_deps\qr4a_fresh_build\LibreXpress.exe` (`SHA256: A2C3EF21942C3051A023F4100352F7FA566973B5804A7D621685DD205D198F87`)

---

## 1. Executive Summary & GO/NO-GO Recommendation

**Recommendation: GO** for QR-4 / QR-4A owner acceptance.

QR-4A closes the fail-closed print-visibility safety gaps identified during the QR-4 review:

1. **Bounded Unsupported-Visibility Detection (`PdfSeparationEngine::detectPrintVisibilityLimitations`):** Extended `detectUnsupportedVisibility()` into a reusable static helper with bounded visited-xref tracking (512-object cap, recursion depth `< 32`), inspecting `/OCProperties /OCGs`, `/D /AS /Event /Print`, page `/Resources /Properties`, nested Form XObjects, Image XObjects, and `/Annots` (`/OC` and `/AP /N`).
2. **Fail-Closed Print TIFF Export (`ExportRasterizer.cpp`):** `MupdfRasterizer::renderBand()` invokes `PdfSeparationEngine::detectPrintVisibilityLimitations()` whenever `renderUsage == RenderUsage::Print`. Any unsupported visibility construct fails closed with `BackendStatus::failed("render.unsupported_visibility", ...)` before any output TIFF is published, leaving pre-existing destination files and the source PDF untouched.
3. **Fail-Closed Print Preflight (`Preflight.cpp` & `MainWindow.cpp`):** `preflightDocument()` (when `usage == RenderUsage::Print`) and `MainWindow::runPreflightChecks()` (when `viewerUsage_ == RenderUsage::Print`) emit `Severity::Error` (`"unsupported-print-visibility"`) while preserving structural findings.
4. **Preserved Non-Printing Annotation Regression Coverage (`quality_qr4_core_test.cpp`):** Added explicit Section 6 coverage verifying that non-printing (`/F 0`) annotations are excluded from Print `ExportRasterizer` output while printable (`/F 4`) overprinting annotations retain their plate coverage.
5. **Mutation & Stability Closure:** Confirmed `ExportRasterizer` fail-closed refusal via isolated mutation (`mutation_export_vis_bypass.log`), explained why the `PropertyContext::renderUsage` mutation survived in QR-4 (`pendingRender_` short-circuits stale callbacks before context comparison, making `PropertyContext::renderUsage` defense-in-depth), and verified 50/50 local and fresh CTest, 23/23 goldens, 10,634/10,634 scanner checks, 41/41 JPX runs, and 10/10 `phase7_7_integration_test` runs.

---

## 2. Stage A — Unsupported Visibility Detection Coverage

`PdfSeparationEngine::detectPrintVisibilityLimitations(void* fzCtx, void* fzDoc, int pageIndex, std::vector<std::string>* warningsOut, std::string* error)` (`core/PdfSeparationEngine.h`, `core/PdfSeparationEngine.cpp`) performs bounded traversal over:

- **Document `/OCProperties`:**
  - `/OCGs` array: detects `/Usage /Print /PrintState /ON` combined with `/D /OFF` (default-OFF OCGs that MuPDF 1.28.7 keeps hidden in Print mode).
  - `/D /AS` (automatic-state application arrays): flags `/Event /Print` entries that MuPDF 1.28.7 does not evaluate.
- **Page & Resource Subtrees (bounded `visitedXrefs` up to 512, `depth < 32`):**
  - Page `/Resources /Properties`
  - Nested Form XObjects (`/Subtype /Form`) and their `/OC` + `/Resources`
  - Image XObjects (`/Subtype /Image`) and their `/OC`
  - Page `/Annots` entries, checking both `/OC` and normal appearance `/AP /N` (direct or state-dictionary sub-streams)
  - Any referenced `/OCMD` containing `/VE` (visibility expressions unsupported by MuPDF 1.28.7)

`PdfSeparationEngine::detectUnsupportedVisibility()` delegates directly to `detectPrintVisibilityLimitations()`.

---

## 3. Stage B — Production Enforcement Audit

| Surface | Print-Usage Policy | Behavior on Unsupported Visibility | Implementation |
|---|---|---|---|
| **Viewer** | Follows `viewerUsage_` (`View` or `Print`) | Allows safe visual inspection; surfaces warnings in `visibilityWarnings_` and Print Preflight | `MainWindow::onRenderFinished()`, `MainWindow::runPreflightChecks()` |
| **Coverage & TAC** | Explicit `RenderUsage` (`Print` for print-oriented inspection) | Warnings/unsupported-visibility status propagated alongside structural results | `PdfSeparationEngine::detectUnsupportedVisibility()` |
| **Preflight (Core & UI)** | `Print` usage in `preflightDocument()` and `MainWindow` Print mode | Emits `Severity::Error` (`"unsupported-print-visibility"`) while preserving structural findings | `core/Preflight.cpp`, `app/MainWindow.cpp` |
| **TIFF Export (Composite & Separation)** | Snapshot `RenderUsage::Print` at job creation | Fails closed with `BackendStatus::failed("render.unsupported_visibility", ...)` before publication; `ExportOutputTransaction` cleans staging and preserves existing destination | `core/export/ExportRasterizer.cpp` |

---

## 4. Stage C & D — Fixtures & Annotation Regression Preservation

- **Section 5 (`quality_qr4_core_test.cpp`):**
  - Nested Form XObject containing an `/OCMD` with `/VE` visibility expression.
  - `/OCProperties /D /AS` with `/Event /Print`.
  - Verifies `preflightDocument(..., RenderUsage::Print)` emits `unsupported-print-visibility` (`Severity::Error`).
  - Verifies `MupdfRasterizer::renderBand()` with `RenderUsage::Print` fails closed with `render.unsupported_visibility` and publishes no TIFF.
- **Section 6 (`quality_qr4_core_test.cpp`):**
  - Preserves non-printing (`/F 0`) annotation exclusion in `ExportRasterizer` Print output (addressing the QR-4 `/F 4` change on `annot_ap_stroke` in `tiff_composite_export_test.cpp`).
  - Verifies printable (`/F 4`) overprinting annotation retains CMYK plate coverage.
- **UI Print Preflight (`quality_qr4_ui_test.cpp`):**
  - Opens `ui_unsup.pdf` in `Print` mode and verifies `findingsCountForTest() >= 1` (`unsupported-print-visibility` Error surfaced in UI).

---

## 5. Stage E — Mutation & Surviving-Mutation Analysis

| Mutation | Target | Result | Evidence |
|---|---|---|---|
| **Export visibility bypass** | Removed `d.settings.renderUsage == RenderUsage::Print` refusal in `ExportRasterizer.cpp` | **DETECTED** (`quality_qr4_core_test` failed at `FAIL 381: !st.isOk()`) | `spikes/evidence/quality/qr4a/mutation_export_vis_bypass.log` |
| **`PropertyContext::renderUsage` omission (QR-4)** | Omitted `viewerUsage_` from `PropertyContext` | **SURVIVED (Explained)** | `MainWindow::setRenderUsage()` sets `pendingRender_ = true` when `busy_` is true; `onRenderFinished()` checks `if (pendingRender_) { renderCurrentPage(); return; }` before `result.propertyContext == currentPropertyContext()`. Thus `PropertyContext::renderUsage` acts as defense-in-depth (also guarding `updateObjectProperties()` and `openColorReplacementDialog()`). |

---

## 6. Qualification Results

All checks ran after the final QR-4A edit with zero `MUTATION` markers remaining:

| Check | Local (`D:\ketan\github\pdffix_quality_deps\release`) | Fresh Detached (`8f8c42f` in `qr4a_fresh_build`) | Evidence |
|---|---|---|---|
| **Release Build (Compile 4 / Link 1)** | PASS (`[125/125]`) | PASS (`[281/281]`) | `local_build.log`, `fresh_build.log` |
| **Serial CTest (`-j 1`)** | **50/50 PASS** (`394.94 s`) | **50/50 PASS** (`373.96 s`) | `local_ctest.log`, `fresh_ctest.log` |
| **Rendering Goldens (`23/23`)** | **23/23 PASS** | **23/23 PASS** | `local_goldens.log`, `fresh_goldens.log` |
| **Golden Manifest SHA-256** | `8FB4953F...A5F15D9C` | `8FB4953F...A5F15D9C` | `local_golden_sha256.log`, `fresh_golden_sha256.log` |
| **Scanner Equivalence** | **10,634/10,634 PASS** | **10,634/10,634 PASS** | `local_scanner.log`, `fresh_scanner.log` |
| **JPX Concurrency (`5` rounds)** | **41/41 PASS** (`0` crashes) | — | `local_jpx.log` |
| **QR-3B 10x `phase7_7_integration_test`** | **10/10 PASS** (`61` checks/run) | — | `local_phase7_7_10x.log` |

---

## 7. Changed-File Inventory

- `core/PdfSeparationEngine.h`
- `core/PdfSeparationEngine.cpp`
- `core/export/ExportRasterizer.cpp`
- `core/Preflight.cpp`
- `app/MainWindow.h`
- `app/MainWindow.cpp`
- `core/tests/quality_qr4_core_test.cpp`
- `app/tests/quality_qr4_ui_test.cpp`
- `docs/quality/QR4A_PRINT_VISIBILITY_SAFETY_REPORT.md`
- `docs/quality/REVIEW_FINDINGS_REGISTER.md`
- `docs/quality/QUALITY_RISK_REGISTER.md`
- `docs/quality/QUALITY_REGRESSION_MATRIX.md`
- `spikes/evidence/quality/qr4a/*`

---

## 8. Remaining Limitations (Tracked, Not Resolved by QR-4A)

- MuPDF 1.28.7 does not evaluate `/D /OFF + /PrintState /ON` (`/AS`) or `/OCMD /VE` visibility expressions. QR-4A detects and fails closed on these constructs in Print Preflight and Print TIFF Export rather than silently publishing approximate output.
- External RIP validation remains pending.
- QR-5 (TIFF polarity/export items `H12`, `M1–M4`), QR-6 (resource/complexity bounds `H7`, `H11`), and QR-7 (responsiveness `H10`, `M12–M17`, `M20`) remain open for their respective phases.
