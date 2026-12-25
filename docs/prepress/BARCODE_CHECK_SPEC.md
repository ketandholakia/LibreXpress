# Barcode check: specification

Date: 2026-12-25
Status: **stage 1 is approved and implemented. Stages 2 and 3 are not approved.** Section 12 lists the decisions.

**The barcode check reads the barcodes of a page from its printing plates, and says what could stop a scanner from reading
them.** It only reads. It never changes a PDF.

It is not a verifier. It cannot give an ISO/IEC 15416 or 15415 grade, because a grade is measured on the printed label.

## 1. Sources

This specification is based on ISO 32000-2, the MuPDF 1.28.7 source with its ZXing-C++ library (Apache 2.0), the existing
LibreXpress code, public GS1 documents and the measurements in section 6. Checking barcodes is common prepress work, and
other products offer it. This document contains no code, internal names or screen designs from any other product, and none
may be used to implement it.

GS1 documents used: [GSCN 22-031](https://ref.gs1.org/standards/genspecs/gscn/2022/GSCN_22-031_ASP.pdf) (sizes and quiet
zones of EAN-13), the [GS1 Sweden size guide](https://gs1.se/en/guides/how-to-guides/size-guide/) (EAN-8, UPC, GS1-128) and
[GS1 UK on colours](https://gs1uk.org/knowledge-hub/barcodes/what-colour-should-a-barcode-be). The numbers in 5.4
were checked against a copy of the GS1 General Specifications, release 26, on another website, and the GS1 Sweden guide.
**The official document could not be opened.** Size limits given for UPC-A and UPC-E by name were not found; they use the
EAN-13 values. Compare 5.4 with the official document when you can.

## 2. Terms

| Term | Meaning |
|---|---|
| Module (X) | The width of the narrowest bar. 0.330 mm is 100% for EAN and UPC. |
| Quiet zone | The empty space that a code needs beside it, counted in modules. |
| Bar width reduction | Bars drawn narrower on purpose, because ink spreads on press. |
| Scanner picture | The plates seen in red light, in which most scanners read. |
| Plate picture | One plate, or all plates together, without regard to colour. |

## 3. What exists today

- MuPDF contains ZXing, and it is already linked into LibreXpress. MuPDF's own function returns only one code and no
  position, so the check calls ZXing directly. The program must be compiled with the same ZXing settings as the library;
  `CMakeLists.txt` already lists them for the old experiment. With other settings the program corrupts its memory.
- An experiment from an earlier phase, `spikes/phase5_barcode_spike.cpp`, reads whole gray pages. `testdata/phase5_barcodes.pdf`
  has 20 test pages. Both can be used for tests. The experiment does not look at inks.
- The preflight takes a wide image for a probable barcode in the safe-margin rule. That rule stays as it is.

## 4. Scope

| Feature | Stage 1 | Stage 2 | Stage 3 |
|---|---|---|---|
| Find and read all codes on the page: EAN, UPC, Code 128, ITF, Code 39, QR, Data Matrix | Yes | Yes | Yes |
| Look at one area that the user marks | Yes | Yes | Yes |
| Check digit, and an expected number typed by the user | Yes | Yes | Yes |
| Inks, estimated contrast in red light, inverted codes | Yes | Yes | Yes |
| Direction of the bars to the web | Yes | Yes | Yes |
| Exact size, bar width reduction and quiet zones of EAN and UPC | Yes | Yes | Yes |
| The same measurements for Code 128, ITF, QR and Data Matrix | No | Yes | Yes |
| GS1 content, for example a batch number and a date in GS1-128 | No | Yes | Yes |
| All pages, and results in the preflight report | No | Yes | Yes |
| Make a new barcode, or replace one | No | No | Yes |
| ISO grade | No | No | No |

## 5. Rules

### 5.1 The most important rule

**"No barcode found" never means "the barcodes are fine".** Codes with the worst faults are the ones that a reader does not
find (section 6). So:

1. Search without regard to colour too (5.2), so that a code in red ink is found and reported.
2. If nothing is found, say *No barcode was found. If there is one, mark its area and check again.* Show no green tick.
3. If the user marks an area and it cannot be read, report that as an error.
4. Always show how many codes were found, so that the user can count them.

### 5.2 Finding

1. Draw the plates at 300 ppi, with overprint, as they print. Search large pages in overlapping parts. The overlap must be
   larger than the largest code to be found; a code that is cut in two must be found in one of the parts.
2. Search in this order: the scanner picture, all plates together, and each plate alone. Search each one inverted too.
3. The scanner picture combines what each ink reflects in red light. Read it, and the picture of all plates, in two
   ways: first with the inks added, then multiplied. Multiplying moves the edges of bars that print in several inks, and
   such codes are then not read. Adding makes a code in one ink pale beside a rich black. It can also show bars that
   nobody can see, such as black overprinted on green: throw such a reading away. The red part of the ink's display
   colour stands for what it reflects. It is an **estimate**, and the window says so.
4. Two results in the same place with the same content are one code. The first picture in the order counts.
5. In a marked area, put white around it before reading, so that a missing quiet zone does not hide the code. If that
   fails, try again with the bars made up to 0.15 mm wider and narrower, and say that this was needed. Draw the area at
   600, 900 and 300 ppi: where the bars fall between the pixels decides about codes that are hard to read. QR Code and
   Data Matrix have no bars, so they are not searched with changed widths.
6. A marked area often holds a part of the neighbouring artwork. If nothing is read, make everything dark that touches the
   edge of the area white, and try again. Then try the area turned by 45 degrees: the reader misses codes near that angle.
   Measuring always uses the unchanged plates.
7. Whether a code is lighter than its background comes from the plates: compare it with the space just outside its ends. Do
   not use the picture in which it was read, because point 6 can turn an inverted picture the right way round again.

### 5.3 Believing a result

A reader can return a wrong number that looks valid. It happened once in the measurements.

1. For EAN and UPC, draw the code at up to 1200 ppi and follow a line through it. Compare its edges with the pattern of the number that
   was read. The number of edges must be the same, and no edge may be more than a quarter of a module away from its place.
2. Throw away a result that does not fit. If two different numbers were read in one place, keep the one that fits.
3. If a result with a wrong check digit fits the bars, report it as a code with a wrong check digit. Otherwise do not show
   it: failed readings are common in ordinary artwork.
4. The reader checks the other kinds of code only with their own check characters. Code 39 and ITF may have none. Say so
   next to such a result.

### 5.4 What is reported

| Check | Error | Warning |
|---|---|---|
| Check digit | Wrong | - |
| Expected number | EAN and UPC: different from the typed one | Code 128, Code 39, ITF: the text is not exactly the same (for GS1-128, brackets may be left out) |
| Readable in the scanner picture | No, and the estimated contrast is below 40%, for example red bars | No, but the contrast is 40% or more: *hard to read* |
| Inverted | Light bars on dark, for EAN and UPC | For other codes |
| Estimated contrast | Below 40% | Below 60% |
| Size of EAN and UPC | Below 80% or above 200% | Below 100% |
| Quiet zones, EAN-13 | Below 11 modules on the left or 7 on the right | - |
| Quiet zones, EAN-8 | Below 7 on either side | - |
| Quiet zones, UPC-A | Below 9 on either side | - |
| Quiet zones, UPC-E | Below 9 on the left or 7 on the right | - |
| Height of EAN and UPC | - | Below the height for this size |
| Bar width | - | Bars wider than they should be; reduction of more than a third of a module |
| Bars across the web | - | Bars at a right angle to the direction in which the web runs |
| Slanted | - | Not at 0, 90, 180 or 270 degrees |
| More than one ink in the bars | - | Register errors make the bars wider |

1. Always show the measured value, not only the verdict: *Size 80% (module 0.264 mm), reduction 0.050 mm*.
2. The contrast limits are suggestions of LibreXpress, not GS1 limits. The owner can change them.
3. The direction of the web is a setting, because the PDF does not know it. Suggest top to bottom, as in step and repeat.
4. QR Code and Data Matrix are not compared with the expected number, and the result says so. For GS1-128 (symbology
   identifier `]C1`), brackets may be typed or left out because the bars hold no brackets; in all other codes brackets
   are real characters and must match exactly.
5. If EAN or UPC bars have uneven widths (more than a quarter of a module from their place, for example in a
   low-resolution image), size, quiet zones and height are not measured and the warning says so.
6. The measured contrast decides whether a red scanner sees the bars. Which picture could be read does not decide it: a
   reader can fail for other reasons, for example wrong bar widths.
7. A code on a clear or metallic label depends on the white ink. The plates do not show what the material
   reflects. Say so if the page has an ink with a technical name such as *White*.

### 5.5 Measuring EAN and UPC

1. Turn the line of 5.3 to the direction of the code. A line that is not at a right angle to the bars gives too large
   values: 5% at 30 degrees.
2. Measure in the picture in which the code was found. For black bars on green, for example, that is the black plate.
3. Find each edge halfway between the darkest and the lightest value in the code.
4. Calculate the module, the reduction and the position together from all edges, so that the reduction does not change the
   size.
5. Follow the paper outward from the first and the last bar until the brightness changes by more than a tenth of the
   contrast. The page edge does not end a quiet zone in the calculation; say *page ends here*.
6. Measure at three heights and report the worst value of each check.
7. The standard moves some edges inside the digits 1, 2, 7 and 8 by 1/13 module. Compare the edges with both patterns,
   with and without this, and use the one that fits better. Otherwise a correct code seems to have a bar width reduction.
8. For bars in several inks, add the inks for measuring instead of multiplying them. Multiplying made such bars 0.008 mm
   too wide.

## 6. What was measured

Measured on 2026-12-25 with a prototype. 40 pages with a drawn EAN-13 each had one property changed. One more page had 30
codes.

| Case, whole page at 300 ppi | Scanner picture | Search without regard to colour |
|---|---|---|
| Black, cyan, blue or green bars; blue on yellow; black on red | Read | - |
| 60%, 80% and 100% size | Read | - |
| Turned by 2, 5, 15, 30, 90 and 180 degrees | Read | - |
| Turned by 45 degrees | **Not found** | **Not found** |
| Magenta, yellow or red bars | **Not found** | Read |
| Black bars on green | **Not found** | Read, from the black plate |
| White bars on black | **Not found** | Read, inverted |
| Left quiet zone 7 modules or more | Read | - |
| Left quiet zone 5 modules or less | **Not found** | **Not found** |
| Bars 0.05 or 0.10 mm narrower | Read | - |
| Bars 0.15 mm narrower or more | **Not found** | **Not found** |
| Wrong check digit | Returned as a failed reading | - |

- 30 codes on a page of 1010 x 730 pt were all found at 300 ppi. At 150 ppi only 24 were found.
- **Marked area with white around it:** codes with 5, 3 and 1 modules of quiet zone were read. With the bars made wider in
  steps of 0.05 mm, codes with 0.15, 0.20 and 0.25 mm reduction were read too, and narrower bars helped codes that were
  0.10 and 0.15 mm too wide.
- **Accuracy at 2400 ppi:** the module was right to 0.0001 mm and the reduction to 0.0005 mm. Quiet zones of 11, 7 and 3
  modules came out as 11.0, 7.0 and 3.0. No edge was more than 0.0014 mm from its place.
- **One false result:** in the code with 0.10 mm reduction, the search without regard to colour also returned a UPC-A
  number that is not there. The check in 5.3 is there for this.
- **False alarms:** 373 pages in 262 test files and layouts without barcodes gave no result. That includes one real label.
- **Time:** all pictures of a small page took 0.15 to 0.25 seconds, and the real label 0.8 seconds.

The numbers above are from the prototype. The finished program was measured on the same day:

- **Accuracy at 1200 ppi** is within the limits of the tests in section 11: 0.001 mm for the module, 0.002 mm for the
  reduction and 0.05 modules for the quiet zones.
- **False alarms:** 386 pages in 263 files without barcodes gave no result. That includes one real label.
- **Time of a marked area:** below a second when the code is read at once. An area of 70 x 32 mm in which nothing can be
  read took up to 6 seconds, because everything is tried.
- **Time:** 0.4 seconds for a label of 180 x 63 mm with 3 inks. A layout of 1000 x 1000 mm with 168 codes and 3 inks took
  32 to 37 seconds. That misses the target in section 7; every code is drawn again to measure it.

**Not tested yet:** a real label with a barcode, codes made with a barcode font, and scanning a print.

## 7. Speed and memory

- Target: 2 seconds for a label, and 20 seconds for a layout of 1000 x 1000 mm. The second one is not reached with many
  codes (section 6).
- Draw and search one part at a time. Do not keep the plates of a whole layout.
- The search runs in the background and can be cancelled.

## 8. Program structure

- New files `core/BarcodeCheck.h` and `core/BarcodeCheck.cpp`, without Qt. ZXing headers are included only there.
- `findBarcodes(input, options, cancel, progress, &codes, &error)` returns for each code: kind, content, corners, angle,
  picture in which it was found, inks, and the measured values.
- A separate function turns the values into errors and warnings. It needs no PDF, so that every limit can be tested alone.
- Catch every exception of ZXing before it reaches MuPDF code. MuPDF leaves functions with `longjmp`.
- The settings ZXing was built with go into one place in `CMakeLists.txt`. A test reads one code, so that a wrong setting
  is noticed.

## 9. User interface

- A new panel **Barcodes** beside **Preflight**, with the button **Check this page** and the button **Mark an area**.
- One entry for each code: kind, number, and the number of errors and warnings. A click shows the code on the page with a
  frame, and lists the measured values below.
- Fields: expected number (empty) and direction of the web.
- The check uses the page as it is on screen, with pending changes or without them, and says which one. Results disappear
  when the page changes.
- Errors and warnings have words and a symbol, not only a colour. All fields can be reached with the keyboard.
- One line is always visible: *This checks the artwork. It does not replace a scan of the printed label.*

## 10. Errors

| Case | Message |
|---|---|
| Nothing found | No barcode was found. If there is one, mark its area and check again. |
| Marked area cannot be read | No barcode could be read in this area. A scanner would probably fail too. |
| Part of the page is damaged | Part of the page could not be drawn, so barcodes may be missing. |
| Cancelled | The check was cancelled. The list is not complete. |

## 11. Acceptance tests

| ID | Case | Expected |
|---|---|---|
| BC-01 | Every kind in section 4, drawn as vector and as image | Right kind, content and place |
| BC-02 | EAN-13 turned by 0, 90, 180 and 270 degrees, and on a turned page | Read; right direction to the web |
| BC-03 | Magenta, yellow and red bars | Found; error for red light |
| BC-04 | Black on red; black on green | No error; error |
| BC-05 | White on black | Found; error |
| BC-06 | Wrong check digit | Error with the number that was read |
| BC-07 | Sizes 79%, 80%, 100%, 200% and 201% | Right verdict; module within 0.001 mm |
| BC-08 | Reduction and growth of 0.05 and 0.10 mm | Within 0.002 mm; the size does not change |
| BC-09 | Quiet zones of 11, 10.9, 7 and 6.9 modules, left and right | Right verdict within 0.05 modules |
| BC-10 | Quiet zone of 3 modules, marked area | Read; error |
| BC-11 | Marked area without a code | Error, not "no problems" |
| BC-12 | The false UPC-A result of section 6 | Not shown |
| BC-13 | 30 codes on a page, and a code on the border of two parts | Each one found once |
| BC-14 | Pages without a code: text, lines, patterns, images | Nothing found, and the message of section 10 |
| BC-15 | Bars in a spot ink, in rich black, and black with overprint | Right inks; warning for more than one ink |
| BC-16 | Expected number: the same, and one digit different; other kinds of code | No error; error; warning or note |
| BC-17 | Cancel, damaged page, page with a very large size | Messages of section 10; no crash |
| BC-18 | The PDF before and after a check | The same bytes |
| BC-19 | Click on an entry | The frame is at the code, also when zoomed and on a turned page |

Mutation tests: a red ink counted as dark, the edge check left out, quiet zone sides exchanged, a limit off by one module,
and "nothing found" shown as success. A test must notice each one.

Before the first real use, compare one job with a barcode verifier or at least a scanner.

Beside these there are tests for the notes, the digits 1, 2, 7 and 8, slanted codes, and closing a window during a check.
Added after a test with a real report file (Code 39 in RGB black, bars rounded to a grid of 0.75 pt):

| ID | Case | Expected |
|---|---|---|
| BC-20 | Bars in four inks on such a grid; contrast against the picture that was read | No error about red light; red bars still give it |
| BC-21 | The same in a marked area; codes that really are lighter | Never called lighter; the others still are |

A page of very large size (BC-17) was only timed by hand; it is not an automatic test.

## 12. Decisions for the owner

Stage 1 was approved on 2026-12-25 with the recommended answers to 1, 3 and 4. Questions 2 and 5 are still open.

1. **Approve stage 1?** Recommended: yes. It only reads, so it cannot damage a job.
2. **Which codes do you use most?** Recommended: measure EAN and UPC exactly in stage 1, and only read the others. If you
   mostly print QR, Data Matrix or Code 128, one of them should be measured first.
3. **Does size below 100% give a warning?** Recommended: yes for flexo. The standard allows 80%, but small codes are harder
   to print.
4. **Which contrast limits?** Recommended: error below 40%, warning below 60%, as an estimate.
5. **Do you have a real label with a barcode for testing?** That would help more than any drawn test. It stays on this
   computer and does not go into the repository.
