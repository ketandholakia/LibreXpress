# OE-3A Stage A1 evidence

See the [Stage A1 report](../../../docs/prepress/OE3A_STAGE_A1_FORM_ISOLATION_REPORT.md).
The existing local Release build was reused. Build only the spike target
and run the three modes in the same build:

```powershell
$build = 'D:/ketan/github/pdffix_objectedit_deps/oe1'
cmake --build $build --target oe3a_spot_tint_probe --parallel 1
& "$build/oe3a_spot_tint_probe.exe" --stage-a1
& "$build/oe3a_spot_tint_probe.exe"
& "$build/oe3a_spot_tint_probe.exe" --inherited-form
```

The expected exit codes are 0, 0 and **1**, respectively. The inherited
Form case is a permanent negative, not an allowed preservation result.
The matrix contains the full original page/Form operator and resource
comparison, all-plate and RGB comparisons, and preflight decisions.
Guarded rejection cases produce no staged output; their separately labelled
laboratory witnesses exist only for the duration of the probe.
