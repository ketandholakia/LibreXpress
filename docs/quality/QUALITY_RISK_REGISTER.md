# Quality risk register — QR-1

QR-1 local/fresh gates passed at `f37f6fb`; risks below remain explicit
limitations, not an authorization to begin later work.

See `QR0_ERRATA.md` for corrections to initial reconciliation claims.

| Risk | QR-1 disposition | Remaining limitation / gate |
|---|---|---|
| C1 hostile blend metadata terminates process | Bounded flat, type-validated inspection; isolated timed child regressions | Conservative unknown/incomplete, never a clean Normal result for rejected metadata |
| H8 preflight outlives window/engine/cancel flag | Cancel and join before dependent state; atomic progress with GUI-only widgets | Current page cannot be interrupted; join may wait on a slow page (H7/H10, later approval) |
| H9 wrong hover ink percentages | Background extraction does not cache; full render identity checked | A genuinely superseded cache gives unavailable, not a sample from another render; mutex responsiveness remains H10 |
| QR-1D invalid numeric conversion/clamp | Finite/order/bounds checks before clamp/round/cast | Full hostile-PDF memory/complexity budgets remain QR-6 |
| QR-1D short bleed plan | Reopened document's count validated before indexing | No publication migration or old-write-path safety claim (H4/H5/Low remain open) |
| QR-1D repeated async start | Claim before thread creation; serialized lifecycle | Callers must still own the job through callbacks and not destroy/join it from its own worker. OS thread-launch failure is rethrown after resetting the claim; callers must handle it |
| QR-1D partial thread creation | Join all successfully started compositor workers before failure return | Failure injection models resource exhaustion; no OS resource-exhaustion experiment |
| Rendering drift | All 23 approved goldens and immutable SHA gate | No intentional render changes authorized |
| Shared machine RAM / build collision | One Release build at a time, generated pools compile 4/link 1 | Tool wrapper timeout is not proof that Ninja stopped |
| Remaining press correctness | H1–H6/H12 and later findings remain open | NO-GO for public print qualification; QR-2+ requires owner approval |
| Protected state | Dedicated branch/worktree/build; no dependency edits | No QA2 rebuild, merge, push, tag, package or release |
