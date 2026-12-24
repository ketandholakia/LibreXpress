# OE-1 development evidence

- `baseline_ctest.log`: unchanged binaries before implementation (32/32).
  `baseline_golden.log`: explicit 23/23 rerun on those same binaries.
- `generate_fixtures.py`, `fixtures/`: deterministic rotated/CropBox/UserUnit
  PDF with `/OP true`, `/op false`, `/OPM 1`; tested by
  `oe1_properties_test` for separate observed paint-channel states.
  Independently regenerated in the approved temporary directory; SHA-256
  matched `682BA696C8937482ED44AA216C4A1F0C692DDE9AC6B718E3682B94EE516F8709`.
- `run_build.cmd`: isolated full Release build command. With no arguments
  uses current worktree and `D:\ketan\github\pdffix_objectedit_deps\oe1`;
  optional source/build paths permit a **fresh checkout** after commit.
- `screenshots/`: automatically captured Qt offscreen widget images
  for vector, text, image and mixed sample summaries under Light/Dark.
  They are **synthetic model inputs**, not proof of real desktop or screen
  reader behavior. When no CMYK display ICC is loaded the swatch is explicitly
  unavailable rather than a guessed RGB tint. `oe1_toolbar_test` also opens an actual PDF through
  `MainWindow`, checks canvas containment and hover independence.
- `final_ctest.log`: 34/34 after the change. `final_local_build.log` and
  `final_fresh_checkout_build.log`: final local and detached-checkout
  builds with 0 errors.
- Approved golden SHA-256 was rechecked after tests; it did not change.

No golden reference file was regenerated.
