# PDF/X-4 check: specification

Date: 2026-12-29
Status: **stage 1 is implemented as experimental.** On 2026-12-29 the owner chose to proceed without the standard's text,
so the rules in 5.4 are still unverified. Section 12 lists the decisions.

**The PDF/X-4 check lists what in a PDF breaks the rules of PDF/X-4.** It only reads. It never changes a PDF.

It is not a certification. A file in which it finds nothing may still be rejected by another checker.

## 1. Sources

- ISO 15930-7:2010, *PDF/X-4 and PDF/X-4p using PDF 1.6*.
  **Only a public preview was read:** the contents list, scope, normative references and first definitions of the 2010
  and 2008 editions. **The technical requirements (clause 6) were not read.**
- ISO 32000 (PDF), the MuPDF source and the existing LibreXpress code.

The clause numbers in 5.4 come from the contents list. **The rule written beside each clause comes from general knowledge
of PDF/X-4, not from the standard's text. Each one must be compared with the standard before it is implemented**
(decision 1). The check says so in its window and its reports. This document copies no text of the standard.

## 2. Terms

| Term | Meaning |
|---|---|
| Output intent | The entry in the PDF that names the printing condition, normally with an ICC profile. |
| PDF/X-4 | All that is needed to print is inside the file, including the ICC profile. |
| PDF/X-4p | The same, but the ICC profile may be outside the file and is only referred to. |
| Claim | The file's own statement, in its metadata, that it is PDF/X-4. |
| Fail / Warning / Not checked | The three kinds of result. |

## 3. What exists today

- **Preflight** checks each page: fonts that are not embedded, TrimBox and BleedBox, transparency, RGB and Lab colours.
  Its limits and severities come from a profile. It has no checks for the document as a whole.
- The export code reads OutputIntents to find a profile (`core/export/ExportRasterizer.cpp`). It does not judge them.
- Step and repeat and imposition keep the OutputIntents of the source.
- The engine refuses a PDF that needs a password. A PDF that is encrypted but opens without one is accepted.
- HTML and CSV reports are written from a list of results per page (`core/PreflightReport.*`).

## 4. Scope

| Feature | Stage 1 | Stage 2 | Stage 3 |
|---|---|---|---|
| Document checks: claim, output intent, encryption, trapped key, document ID, actions | Yes | Yes | Yes |
| Page checks: boxes, fonts, annotations, forbidden XObjects, filters, transfer functions | Yes | Yes | Yes |
| Device colours against the output intent | Yes | Yes | Yes |
| Deep checks: font widths and encodings, ICC profile contents, JPEG 2000 data, halftones, optional content, limits | No | Yes | Yes |
| PDF/X-4p, PDF/X-1a, PDF/X-3 | No | No | Yes |
| Fix a file, or convert it to PDF/X-4 | No | No | Yes |

## 5. Rules

### 5.1 The most important rule

**A check that did not run is never a pass.**

1. The result lists every rule with one of: *passed*, *failed*, *warning*, *not checked*.
2. The summary never says "conforms" or "compliant". With no failure it says: *No problem was found by the rules listed
   below. This is not a certification.*
3. The rules that stage 1 does not have (section 4) are listed as *not checked*, every time.
4. If a part of the file cannot be read, or a traversal limit is reached, the rules concerned are *not checked*.

### 5.2 Separate from preflight profiles

The check is its own action with its own result list. The severities are fixed, because a rule of a standard is not a
preference. It does not change preflight profiles or their results. Preflight thresholds such as total ink or image
resolution are not part of PDF/X-4 and are not repeated here.

### 5.3 What is examined

The check reads the file as saved on disk, not the After view. It walks everything a page can draw: page content, Form
XObjects, patterns, Type 3 glyphs, soft masks and annotation appearances. The existing resource walk for ink names in the
export code is the model.

### 5.4 Stage 1 rules (all to be verified, see section 1)

| ID | Clause | Rule as understood | Result when broken |
|---|---|---|---|
| X01 | 6.11 | The metadata names the file as PDF/X-4 | Fail |
| X02 | 6.10 | XMP metadata exists, has the required identifiers and dates, and agrees with the Info dictionary | Fail |
| X03 | 6.10 | The trailer has a document ID | Fail |
| X04 | 6.4 | Exactly one output intent for PDF/X, with a condition identifier | Fail |
| X05 | 6.4 | The output intent holds a readable ICC output profile for Gray, RGB or CMYK | Fail |
| X06 | 6.4 | Device colours match the output intent, or have a matching default colour space | Fail |
| X07 | 6.4 | Spot colours of one name are defined the same way everywhere | Fail |
| X08 | 6.5 | All fonts in the resources are embedded | Fail |
| X09 | 6.7 | No content or file refers to data outside the file | Fail |
| X10 | 6.8 | No forbidden stream filter (LZW) | Fail |
| X11 | 6.9 | The trapped entry is present and says True or False | Fail |
| X12 | 6.12 | Each page has a TrimBox or an ArtBox, not both | Fail |
| X13 | 6.12 | The boxes lie inside each other as required | Fail |
| X14 | 6.13 | No transfer functions; only permitted halftone and blend settings | Fail |
| X15 | 6.14 | No PostScript XObjects | Fail |
| X16 | 6.15 | The file is not encrypted | Fail |
| X17 | 6.16 | No alternate images, OPI entries or other forbidden image keys | Fail |
| X18 | 6.17 | No annotation that prints on the page area, except as the standard permits | Fail |
| X19 | 6.18 | No actions and no JavaScript | JavaScript: Fail. Other actions: Warning |
| X20 | 6.26 | No XFA form | Fail |
| X21 | 6.1 | The PDF version is not higher than the standard permits | Warning |

A file without a claim (X01) is still checked by all other rules. That answers "how far is this file from PDF/X-4?".

Each result says the page. Document results say *Document*. An object that several pages share is reported at the first
one. Stage 1 compares only the title and the trapped entry for X02, and only transfer functions for X14.

## 6. What was measured

Nothing yet. Before stage 1 is called done, run it on PDF/X-4 files from at least two different producers and compare the
results with another PDF/X checker (decision 3). Record the differences here.

## 7. Speed and memory

- Target: 2 seconds for a label, 10 seconds for 100 pages. Not measured.
- No page is rendered. Each shared object is examined once.
- The check runs in the background, shows progress and can be cancelled.

## 8. Program structure

- New files `core/PdfxCheck.h` and `core/PdfxCheck.cpp`, without Qt. They do not change the PDF.
- `checkPdfx4(path, cancel, progress, &result, &error)` returns every rule with its state and its findings.
- MuPDF calls stay inside `fz_try`; no C++ objects with destructors are crossed by `longjmp`.
- `FontInfo` from the page geometry does not cover annotations, so X08 uses its own walk.
- HTML and CSV output are separate functions beside the existing report functions.

## 9. User interface

- A button **Check PDF/X-4...** in the **Preflight** panel, below *Check all pages...*.
- A window with the summary of 5.1, the failures and warnings first, then the passed and not checked rules.
- A double-click on a page result shows that page.
- **Copy report** and **Export report...** (HTML or CSV).
- Results have words and a symbol, not only a colour. Everything can be reached with the keyboard.
- If there are pending changes, the window says: *The saved file was checked. Pending changes are not included.*

## 10. Errors

| Case | Message |
|---|---|
| File cannot be read | The file could not be read, so it was not checked. |
| Part of the file is damaged | Part of the file could not be read. Some rules were not checked. |
| File was repaired while opening | The file is damaged and was repaired for reading. Results may not match the file. |
| Cancelled | The check was cancelled. The result is not complete. |

## 11. Acceptance tests

`core/tests/pdfx_check_test.cpp` builds the files: one clean file, and one broken file for each rule.
`app/tests/pdfx_ui_test.cpp` covers the button and the window.

| ID | Case | Expected |
|---|---|---|
| PX-01 | The clean file | No failure; "not certification" sentence; stage 2 rules listed as not checked |
| PX-02 | One broken file for each of X01-X21 | Exactly that rule fails or warns |
| PX-03 | The forbidden item inside a form, pattern, soft mask and annotation | Found, with the page |
| PX-04 | Encrypted file that opens without a password | X16 fails |
| PX-05 | Damaged file, repaired file, traversal limit, cancel | Messages of section 10; no rule shown as passed that did not run |
| PX-06 | The PDF before and after a check | The same bytes |
| PX-07 | Preflight results before and after the feature | The same |
| PX-08 | HTML and CSV export with names that contain markup, commas and quotes | Correctly escaped |

PX-07 is covered by the existing preflight tests: the preflight code is unchanged. Mutation builds (a not-checked rule
shown as passed, the walk that skips forms, a second output intent ignored) are not made yet.

## 12. Decisions for the owner

1. **Buy ISO 15930-7:2010?** Decided 2026-12-29: proceed without it. Buy it before the check loses the word
   *experimental*.
2. **Approve stage 1?** Approved 2026-12-29.
3. **Which other checker is the reference, for example Acrobat Preflight or callas pdfToolbox?** Recommended: the one
   your printers use.
4. **Do you have PDF/X-4 files from real jobs?** They would be worth more than drawn tests. They stay on this computer and
   do not go into the repository.
5. **Is PDF/X-1a needed more than PDF/X-4?** Recommended: ask your printers before approving.
