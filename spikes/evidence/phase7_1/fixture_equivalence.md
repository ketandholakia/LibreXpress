# Scanner equivalence: production scanObjects vs experimental Control vs experimental Wrapped

| fixture | pages | objects | images | prod==control | prod==wrapped | wrapped identities | unattributed | note |
|---|---:|---:|---:|---|---|---:|---:|---|
| black_text_knockout.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| bleed_fix_flat_edges.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| bleed_fix_mirror_spot.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| bleed_fix_overprint_edge.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| bleed_fix_rotated_edge.pdf | 1 | 3 | 0 | equal | equal | 0 | 0 |  |
| bleed_fix_single_bg_image.pdf | 1 | 1 | 1 | equal | equal | 1 | 0 |  |
| bleed_fix_single_bg_rect.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| bleed_fix_transparency_edge.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| bleed_mixed_2page.pdf | 2 | 2 | 0 | equal | equal | 0 | 0 |  |
| bleed_ok.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| bleed_short.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| bleed_skip_already.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| bleed_skip_annots.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| bleed_skip_bg_plus_fg.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| bleed_skip_gradient_edge.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| bleed_skip_no_trim.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| bleed_skip_pagegroup.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| bleed_skip_partial.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| bleed_skip_spot_edge.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| clean.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| cmyk_spot_test.pdf | 1 | 63 | 0 | equal | equal | 0 | 0 |  |
| diecut_overprint.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| dieline_no_overprint.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| image_icc.pdf | 1 | 5 | 5 | equal | equal | 5 | 0 |  |
| image_indexed_icc.pdf | 1 | 5 | 5 | equal | equal | 5 | 0 |  |
| no_boxes.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| outside_trim.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| page_boxes_missing.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| page_boxes_phase2.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| phase3_black_modes.pdf | 1 | 3 | 0 | equal | equal | 0 | 0 |  |
| phase3_black_overlap.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| phase3_black_text_form.pdf | 2 | 2 | 0 | equal | equal | 0 | 0 |  |
| phase3_dieline.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| phase3_form_own_resources.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| phase3_hairlines.pdf | 1 | 3 | 0 | equal | equal | 0 | 0 |  |
| phase3_inherited_resources.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| phase3_scaled_form.pdf | 2 | 2 | 0 | equal | equal | 0 | 0 |  |
| phase3_shared_form.pdf | 2 | 2 | 0 | equal | equal | 0 | 0 |  |
| phase3_spot_merge.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| phase3_spot_rename.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| phase3_tiling_pattern.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| phase4_bleed_cases.pdf | 3 | 6 | 0 | equal | equal | 0 | 0 |  |
| phase5_barcodes.pdf | 20 | 15405 | 7 | equal | equal | 7 | 0 |  |
| phase7_images.pdf | 20 | 66 | 65 | equal | equal | 65 | 0 |  |
| preflight_big.pdf | 150 | 600 | 0 | equal | equal | 0 | 0 |  |
| preflight_test.pdf | 2 | 14 | 1 | equal | equal | 1 | 0 |  |
| registration.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| reverse_small.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| rotated.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| safe_margin.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| small_text.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| spot_dupes.pdf | 1 | 2 | 0 | equal | equal | 0 | 0 |  |
| spot_special.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| spot_unused.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| text_embedded.pdf | 2 | 9 | 0 | equal | equal | 0 | 0 |  |
| text_form.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| text_modes.pdf | 4 | 4 | 0 | equal | equal | 0 | 0 |  |
| text_nonembedded.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| text_type3.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| transparency.pdf | 1 | 1 | 0 | equal | equal | 0 | 0 |  |
| v03_f1_magenta.pdf | 1 | 63 | 0 | equal | equal | 0 | 0 |  |
| v03_f2_485.pdf | 1 | 63 | 0 | equal | equal | 0 | 0 |  |
| v03_f3_allspots.pdf | 1 | 63 | 0 | equal | equal | 0 | 0 |  |

## Totals

- fixtures compared: 63, pages: 261, objects: 16440 (image objects: 84)
- production vs experimental Control: mismatched pages 0, scan-success differences 0, max bounds delta 0.000000 pt, max ppi delta 0.000000
- production vs experimental Wrapped (Option A): mismatched pages 0, max bounds delta 0.000000 pt, max ppi delta 0.000000
- Wrapped instrumentation: wrapped operators 120; recorded image objects 84 = identities 84; pointer-matched 84;
  origin XObject 79 / Inline 5 / Unknown 0; unattributed device callbacks 0; operators without callback 1;
  operators with >1 image callback 0; callbacks not recorded by the scanner 10; clip_image_mask uses 3; wrapper errors 0
