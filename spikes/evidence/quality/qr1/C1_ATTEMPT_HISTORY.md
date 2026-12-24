# C1 attempt history (retained, not replaced by the passing run)

The following is a transcription of the prior session's tool results, not
newly reconstructed raw logs. The original baseline crash record remains
in `../qr0/c1_reproduction.log`.

1. Initial standalone probe was compiled without `PDFFIX_HAVE_MUPDF=1`;
   all cases printed `MuPDF not linked; nothing to reproduce.` This run is
   invalid as product evidence. Its PowerShell redirect also failed.
2. Enabling MuPDF exposed probe compile errors (invalid streamed CHECK,
   missing `<fstream>`) and CRT-link errors (missing `/MD`). These were
   harness failures, not product failures.
3. Corrected probe: self/mutual/nested exited `0xC00000FD`. Benign cases
   initially exited `0xC0000409`; cleanup/diagnostics were corrected, and
   the final recorded baseline has clean exits for benign cases.
4. Initial permanent regression: 11 passed; `missing` exited `0xC0000005`.
   Omitting the `/BM` key did not fix it. Breadcrumbs showed it crashed
   during fixture construction. Actual cause: `strcmp(nullptr, ...)`.
5. Retry corrected the null comparison and MiniPdf object references:
   12 cases, 0 failures; focused CTest 1/1 passed in 0.18 s. The initial
   cycle fixtures had incorrect hard-coded references; they are not
   accepted as cycle coverage. The committed fixtures use actual object
   numbers for self and mutual cycles. Oversized input is all-Normal so
   the bound, not an early Multiply match, is tested.

The next `c1_focused.log` is the newly captured successful run. Prior
failed attempts above are retained explicitly; no claim is made that
their overwritten temp logs are recoverable.
