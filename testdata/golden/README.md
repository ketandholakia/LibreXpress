# Golden rendering hashes

`render_hashes.txt` holds the expected FNV-1a hash of each composited RGBA image (one
`name 0xhash` per line, `#` comments). `render_golden_test` fails on any difference.

Hashes are never updated automatically:
- `render_golden_test --print` only prints candidate values and exits 3; it writes nothing.
- The SHA-256 of `render_hashes.txt` is also pinned as `kHashFileSha256` in
  `core/tests/render_golden_test.cpp`. Changing a hash therefore needs two deliberate edits
  (data file + constant) that both appear in review. This is a speed bump against blind
  regeneration, not a security boundary: anyone with commit rights can edit both.

Update procedure (only for an intended rendering change):
1. Explain in the commit message why pixels change and have it reviewed.
2. Run `--print`, inspect, copy the reviewed values into `render_hashes.txt`.
3. Compute the new SHA-256 (`Get-FileHash testdata/golden/render_hashes.txt`) and set `kHashFileSha256`.
UI-only phases must never need this.
