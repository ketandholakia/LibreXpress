# Independent Release baseline (worktree and build isolated)

Branch `feature/object-ink-editing`, initial HEAD
`809c3525047d63cb607deb62df097665d220ae73`;
worktree `D:\ketan\github\pdffix_objectedit`,
build `D:\ketan\github\pdffix_objectedit_deps\baseline`.
All **225/225** Release build steps completed.
Approved `testdata/golden/render_hashes.txt` SHA-256:
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.

The first CTest invocation ran **31/32**. `render_golden_test`
reported **23 cases, all passed**; `scanner_equivalence_test` passed.
Only `export_app_integration_test` failed because its independent
Python decoder calls `QStandardPaths::findExecutable("python")` and the
minimal `vcvars64` PATH supplied by the wrapper contained CMake's
`Scripts` directory but **not** the Python executable's parent
directory. The test reported `!python.isEmpty()` failures (82 test
assertions) and zero independent Python decodes, while 45 TIFF files
were generated and its MuPDF checks proceeded. This is an environment
setup failure, **not** a successful baseline and not an M1A product
regression. The test and product code were not altered.

A full CTest retry using the *same built binaries* with the existing
Python installation prepended to PATH passed **32/32** in 99.41 seconds.
`export_app_integration_test` passed in 21.02 seconds; no test code was
changed. `render_golden_test` passed all 23 approved cases, and
`scanner_equivalence_test` passed. Logs:

- Initial: `D:\ketan\github\pdffix_objectedit_deps_baseline.log`
- Retry: `D:\ketan\github\pdffix_objectedit_deps_ctest_pythonpath.log`

The baseline helper now includes Python's executable directory in
PATH for reproducible future invocation. No build was restarted.
