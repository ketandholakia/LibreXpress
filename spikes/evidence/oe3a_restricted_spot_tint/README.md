# Restricted OE-3A qualification evidence

The [report](../../../docs/prepress/OE3A_RESTRICTED_SPOT_TINT_REPORT.md)
describes the admitted profile and owner checklist. `baseline.log` and
the Ninja pool/provenance captures identify the build inputs.

Build the normal Release test targets, then run CTest serially:

```powershell
$build = 'D:/ketan/github/pdffix_objectedit_deps/oe1'
$env:QT_QPA_FONTDIR = 'C:/Windows/Fonts'
cmake --build $build --parallel 4
ctest --test-dir $build -C Release -j 1 --output-on-failure
```

`oe3a_restricted_test` compares source and staged output to authored
references and exercises refusal, cancellation and publication collision.
`oe3a_form_rejection_test` runs the original and A1 Form fixtures through
production admission and publication. The unguarded development probe
remains separately reproducible:

```powershell
& "$build/oe3a_spot_tint_probe.exe"
& "$build/oe3a_spot_tint_probe.exe" --inherited-form
& "$build/oe3a_spot_tint_probe.exe" --stage-a1
```

The expected exit codes are 0, **1** (the known excluded-Form preservation
failure), and 0, respectively. There is no automatic update path for the
golden reference.

To recapture the UI, set `LX_OE3A_GRAB_DIR` to an absolute directory and
run `oe3a_restricted_ui_test.exe`. The screenshots show the actual dialog
and Before/After workspace with authored PDFs under Qt's offscreen backend.
