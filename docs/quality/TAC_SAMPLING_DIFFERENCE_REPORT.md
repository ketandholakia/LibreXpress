# Total ink sampling: difference report (2026-12-24)

**Change.** "Check all pages" measured rendered total ink (TAC) on a raster 600 px wide, whatever the page
size. It now samples at 150 ppi or finer, in tiles. The owner requested the change on 2026-12-24 (owner
decision 3 in `REVIEW_FINDINGS_REGISTER.md`).

## Existing sample files

All 115 sample PDFs in `testdata` (374 pages, Offset profile) were checked before and after.

- No finding was added, removed or changed in severity, and every reported TAC percentage is the same.
- TAC messages now give the new raster size and the position of the highest value.
- Three pages that cannot be rendered keep their `incomplete-scan` finding, with clearer wording.
- Total time went from 4.9 s to 9.6 s. The 150-page `preflight_big.pdf` went from 1.1 s to 4.8 s.

## Overprinted 400 % overlaps

One overlap, 200 pt tall and of the given width, limit 300 %.

| Page | Width | Before | After |
|---|---|---|---|
| A4 | 0.5 pt, 1 pt | missed | 400 % |
| A4 | 2 pt, 6 pt | 400 % | 400 % |
| 2400 x 1200 pt | 1 pt, 2 pt | missed | 400 % |
| 2400 x 1200 pt | 6 pt | 376 % | 400 % |
| 2 x 1 m | 1 pt, 2 pt, 6 pt | missed | 400 % |
| 200 x 200 in | 2 pt, 6 pt | missed | 400 %, with an `incomplete-scan` note |

Overlaps below 1 pt are found only when they happen to line up with the pixel grid. At 0.25 pt every page
size still misses them.

## Time per page

| Page | Before | After |
|---|---|---|
| A4, simple | 0.01 s | 0.03 s |
| 2400 x 1200 pt, simple | 0.003 s | 0.18 s |
| 2 x 1 m, simple | 0.003 s | 1.0 s |
| 200 x 200 in, simple | 0.006 s | 6 s |
| A4, 3,000 page-sized shapes | 0.9 s | 2.6 s |
| 2 x 1 m, 3,000 page-sized shapes | 0.4 s | 38 s |

Single runs on one PC; treat them as a guide. Cancelling takes effect after the current tile.

## Not changed

Pages with more than 28 spot colours cannot be rendered (MuPDF allows 32 inks in total). Before and after,
they get an `incomplete-scan` finding instead of an ink coverage result.

## Current-page list

The first version of this change left the current-page list on the raster shown in the window (2400 px wide by
default). It now runs the same measurement in the background once the page is shown. The displayed raster only
supplies preliminary findings, labelled as such in the panel and in copied or exported reports.
