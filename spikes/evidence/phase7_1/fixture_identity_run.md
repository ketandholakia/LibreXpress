# S1/S2 identity run: testdata/phase7_images.pdf (20 pages, 82 expectation rows)

## page 0 `basic`

objects 5; recorded images 5; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image G d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image K d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image S d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x4 | XObject | A | p0 | - | fill_image | yes | FlateDecode | flate | None |  | 300x300 | 8 | 300.00 | 300.00 |
| 1 | 1 | x4 | XObject | A | p0 | - | fill_image | yes | FlateDecode | flate | None |  | 300x300 | 8 | 150.00 | 150.00 |
| 2 | 2 | x7 | XObject | G | p0 | - | fill_image | yes |  | raw | None |  | 100x100 | 8 | 144.00 | 144.00 |
| 3 | 3 | x8 | XObject | K | p0 | - | fill_image | yes |  | raw | None |  | 50x50 | 8 | 100.00 | 100.00 |
| 4 | 4 | x3 | XObject | S | p0 | - | fill_image | yes | FlateDecode | flate | None |  | 20x20 | 8 | 72.00 | 72.00 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| a-upright | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 300.0/300.0 vs 300.0/300.0 | 300.000 vs 300.000 | match (0.0e+00) |
| a-reused-bigger | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 150.0/150.0 vs 150.0/150.0 | 150.000 vs 150.000 | match (0.0e+00) |
| gray | 1 | 2 | recorded obj 2 | ok | ok | ok | ok | 144.0/144.0 vs 144.0/144.0 | 144.000 vs 144.000 | match (0.0e+00) |
| cmyk | 1 | 3 | recorded obj 3 | ok | ok | ok | ok | 100.0/100.0 vs 100.0/100.0 | 100.000 vs 100.000 | match (0.0e+00) |
| shared-with-pages-17-18 | 1 | 4 | recorded obj 4 | ok | ok | ok | ok | 72.0/72.0 vs 72.0/72.0 | 72.000 vs 72.000 | match (0.0e+00) |

## page 1 `markers_ctm`

objects 9; recorded images 9; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x5 | XObject | M | p1 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.40 |
| 1 | 1 | x5 | XObject | M | p1 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.40 |
| 2 | 2 | x5 | XObject | M | p1 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.40 |
| 3 | 3 | x5 | XObject | M | p1 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.40 |
| 4 | 4 | x5 | XObject | M | p1 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.40 |
| 5 | 5 | x5 | XObject | M | p1 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.40 |
| 6 | 6 | x5 | XObject | M | p1 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.22 |
| 7 | 7 | x5 | XObject | M | p1 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 1.20 | 4.80 |
| 8 | 8 | x5 | XObject | M | p1 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.44 | 7.84 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| upright | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 2.4/2.4 vs 2.4/2.4 | 2.400 vs 2.400 | match (0.0e+00) |
| rot90 | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 2.4/2.4 vs 2.4/2.4 | 2.400 vs 2.400 | match (0.0e+00) |
| rot30 | 1 | 2 | recorded obj 2 | ok | ok | ok | ok | 2.4/2.4 vs 2.4/2.4 | 2.400 vs 2.400 | match (0.0e+00) |
| mirror-x | 1 | 3 | recorded obj 3 | ok | ok | ok | ok | 2.4/2.4 vs 2.4/2.4 | 2.400 vs 2.400 | match (0.0e+00) |
| mirror-y | 1 | 4 | recorded obj 4 | ok | ok | ok | ok | 2.4/2.4 vs 2.4/2.4 | 2.400 vs 2.400 | match (0.0e+00) |
| rot-mirror | 1 | 5 | recorded obj 5 | ok | ok | ok | ok | 2.4/2.4 vs 2.4/2.4 | 2.400 vs 2.400 | match (0.0e+00) |
| shear | 1 | 6 | recorded obj 6 | ok | ok | ok | ok | 2.4/2.2 vs 2.4/2.2 | 1.952 vs 1.952 | match (0.0e+00) |
| nonuniform | 1 | 7 | recorded obj 7 | ok | ok | ok | ok | 1.2/4.8 vs 1.2/4.8 | 1.200 vs 1.200 | match (0.0e+00) |
| combined | 1 | 8 | recorded obj 8 | ok | ok | ok | ok | 2.4/7.8 vs 2.4/7.8 | 2.390 vs 2.390 | match (0.0e+00) |

| marker placement | TL(red) | TR(green) | BL(blue) | BR(yellow) | verdict |
|---|---|---|---|---|---|
| upright | red ok | green ok | blue ok | yellow ok | PASS |
| rot90 | red ok | green ok | blue ok | yellow ok | PASS |
| rot30 | red ok | green ok | blue ok | yellow ok | PASS |
| mirror-x | red ok | green ok | blue ok | yellow ok | PASS |
| mirror-y | red ok | green ok | blue ok | yellow ok | PASS |
| rot-mirror | red ok | green ok | blue ok | yellow ok | PASS |
| shear | red ok | green ok | blue ok | yellow ok | PASS |
| nonuniform | red ok | green ok | blue ok | yellow ok | PASS |
| combined | red ok | green ok | blue ok | yellow ok | PASS |

## page 2 `singular`

objects 2; recorded images 2; not recorded 4; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x4 | XObject | A | p2 | - | fill_image | yes | FlateDecode | flate | None |  | 300x300 | 8 | 216.00 | 21599998.00 |
| 1 | 1 | x4 | XObject | A | p2 | - | fill_image | yes | FlateDecode | flate | None |  | 300x300 | 8 | 152.74 | 305.47 |
- not recorded (clipped-away): key x4 origin XObject device fill_image ptr yes
- not recorded (clipped-away): key x4 origin XObject device fill_image ptr yes
- not recorded (clipped-away): key x4 origin XObject device fill_image ptr yes
- not recorded (clipped-away): key x4 origin XObject device fill_image ptr yes

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| near-singular-1e-7 | ? | 0 | callback, scanner dropped it (clipped-away) | x4 | | | | | | |
| near-singular-1e-3 | ? | 1 | recorded obj 0 | ok | ok | ok | ok | 216.0/21599998.0 vs 216.0/21600000.0 | 216.000 vs 216.000 | match (0.0e+00) |
| collapsed-parallel | ? | 2 | callback, scanner dropped it (clipped-away) | x4 | | | | | | |
| collapsed-diagonal | ? | 3 | recorded obj 1 | ok | ok | ok | ok | 152.7/305.5 vs 152.7/305.5 | 136.610 vs 136.610 | match (0.0e+00) |
| zero-matrix | ? | 4 | callback, scanner dropped it (clipped-away) | x4 | | | | | | |
| one-column-zero | ? | 5 | callback, scanner dropped it (clipped-away) | x4 | | | | | | |

## page 3 `inline`

objects 5; recorded images 5; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [BI  d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [BI  d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_form F x12 d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [BI  d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_form F x12 d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [BI  d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_form F x12 d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [BI  d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | i:p3:0 | Inline |  | p3 | - | fill_image | yes | Unavailable(InlineDictionaryDiscarded) | raw | None(derived) |  | 4x4 | 8 | 9.60 | 9.60 |
| 1 | 1 | i:p3:1 | Inline |  | p3 | - | fill_image | yes | Unavailable(InlineDictionaryDiscarded) | raw | None(derived) |  | 4x4 | 8 | 9.60 | 9.60 |
| 2 | 2 | i:f12:0 | Inline |  | f12 | 12 | fill_image | yes | Unavailable(InlineDictionaryDiscarded) | raw | None(derived) |  | 4x4 | 8 | 7.20 | 7.20 |
| 3 | 3 | i:f12:0 | Inline |  | f12 | 12 | fill_image | yes | Unavailable(InlineDictionaryDiscarded) | raw | None(derived) |  | 4x4 | 8 | 7.20 | 7.20 |
| 4 | 4 | i:f12:0 | Inline |  | f12 | 12 | fill_image | yes | Unavailable(InlineDictionaryDiscarded) | raw | None(derived) |  | 4x4 | 8 | 7.20 | 7.20 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| inline-a | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 9.6/9.6 vs 9.6/9.6 | 9.600 vs 9.600 | match (0.0e+00) |
| inline-b | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 9.6/9.6 vs 9.6/9.6 | 9.600 vs 9.600 | match (0.0e+00) |
| form-inline-0 | 1 | 2 | recorded obj 2 | ok | ok | ok | ok | 7.2/7.2 vs 7.2/7.2 | 7.200 vs 7.200 | match (0.0e+00) |
| form-inline-1 | 1 | 3 | recorded obj 3 | ok | ok | ok | ok | 7.2/7.2 vs 7.2/7.2 | 7.200 vs 7.200 | match (0.0e+00) |
| form-inline-2 | 1 | 4 | recorded obj 4 | ok | ok | ok | ok | 7.2/7.2 vs 7.2/7.2 | 7.200 vs 7.200 | match (0.0e+00) |

## page 4 `scoped_names`

objects 3; recorded images 3; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image Im1 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_form FO x16 d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Im1 d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_form FI x17 d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Im1 d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x14 | XObject | Im1 | p4 | - | fill_image | yes |  | raw | None |  | 10x10 | 8 | 18.00 | 18.00 |
| 1 | 1 | x15 | XObject | Im1 | f16 | 16 | fill_image | yes |  | raw | None |  | 10x10 | 8 | 18.00 | 18.00 |
| 2 | 2 | x14 | XObject | Im1 | f17 | 17 | fill_image | yes |  | raw | None |  | 10x10 | 8 | 18.00 | 18.00 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| page-Im1 | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 18.0/18.0 vs 18.0/18.0 | 18.000 vs 18.000 | match (0.0e+00) |
| form-own-Im1 | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 18.0/18.0 vs 18.0/18.0 | 18.000 vs 18.000 | match (0.0e+00) |
| form-inherits-Im1 | 1 | 2 | recorded obj 2 | ok | ok | ok | ok | 18.0/18.0 vs 18.0/18.0 | 18.000 vs 18.000 | match (0.0e+00) |

## page 5 `identical_pixels`

objects 3; recorded images 3; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image ImA d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image ImB d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image ImC d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x19 | XObject | ImA | p5 | - | fill_image | yes |  | raw | None |  | 16x16 | 8 | 28.80 | 28.80 |
| 1 | 1 | x19 | XObject | ImB | p5 | - | fill_image | yes |  | raw | None |  | 16x16 | 8 | 28.80 | 28.80 |
| 2 | 2 | x20 | XObject | ImC | p5 | - | fill_image | yes |  | raw | None |  | 16x16 | 8 | 28.80 | 28.80 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| X1-under-ImA | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 28.8/28.8 vs 28.8/28.8 | 28.800 vs 28.800 | match (0.0e+00) |
| X1-under-ImB | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 28.8/28.8 vs 28.8/28.8 | 28.800 vs 28.800 | match (0.0e+00) |
| X2-identical-bytes | 1 | 2 | recorded obj 2 | ok | ok | ok | ok | 28.8/28.8 vs 28.8/28.8 | 28.800 vs 28.800 | match (0.0e+00) |

## page 6 `filters`

objects 7; recorded images 7; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image F0 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image F1 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image F2 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image F3 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image F4 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image F5 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image F6 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x22 | XObject | F0 | p6 | - | fill_image | yes |  | raw | None |  | 16x16 | 8 | 38.40 | 38.40 |
| 1 | 1 | x23 | XObject | F1 | p6 | - | fill_image | yes | FlateDecode | flate | None |  | 16x16 | 8 | 38.40 | 38.40 |
| 2 | 2 | x24 | XObject | F2 | p6 | - | fill_image | yes | ASCIIHexDecode|FlateDecode | flate | None |  | 16x16 | 8 | 38.40 | 38.40 |
| 3 | 3 | x25 | XObject | F3 | p6 | - | fill_image | yes | ASCII85Decode|FlateDecode | flate | None |  | 16x16 | 8 | 38.40 | 38.40 |
| 4 | 4 | x26 | XObject | F4 | p6 | - | fill_image | yes | RunLengthDecode | rld | None |  | 16x16 | 8 | 38.40 | 38.40 |
| 5 | 5 | x27 | XObject | F5 | p6 | - | fill_image | yes | DCTDecode | jpeg | None |  | 8x8 | 8 | 19.20 | 19.20 |
| 6 | 6 | x28 | XObject | F6 | p6 | - | fill_image | yes | FlateDecode | flate | None |  | 16x16 | 8 | 38.40 | 38.40 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| raw | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 38.4/38.4 vs 38.4/38.4 | 38.400 vs 38.400 | match (0.0e+00) |
| flate | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 38.4/38.4 vs 38.4/38.4 | 38.400 vs 38.400 | match (0.0e+00) |
| ahx+flate | 1 | 2 | recorded obj 2 | ok | ok | ok | ok | 38.4/38.4 vs 38.4/38.4 | 38.400 vs 38.400 | match (0.0e+00) |
| a85+flate | 1 | 3 | recorded obj 3 | ok | ok | ok | ok | 38.4/38.4 vs 38.4/38.4 | 38.400 vs 38.400 | match (0.0e+00) |
| runlength | 1 | 4 | recorded obj 4 | ok | ok | ok | ok | 38.4/38.4 vs 38.4/38.4 | 38.400 vs 38.400 | match (0.0e+00) |
| dct | 1 | 5 | recorded obj 5 | ok | ok | ok | ok | 19.2/19.2 vs 19.2/19.2 | 19.200 vs 19.200 | match (0.0e+00) |
| flate-predictor | 1 | 6 | recorded obj 6 | ok | ok | ok | ok | 38.4/38.4 vs 38.4/38.4 | 38.400 vs 38.400 | match (0.0e+00) |

## page 7 `masks_cs`

objects 11; recorded images 11; not recorded 0; clip_image_mask uses 3; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image X0 d1 fill=1 mask=0 clip=0 clipOfMask=1 other=0] [Do_image X1 d1 fill=1 mask=0 clip=0 clipOfMask=1 other=0] [Do_image X2 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image X3 d1 fill=0 mask=1 clip=0 clipOfMask=0 other=0] [Do_image X4 d1 fill=0 mask=1 clip=0 clipOfMask=0 other=0] [Do_image X5 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image X6 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image X7 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image X8 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image X9 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image X10 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image X3 d1 fill=0 mask=0 clip=1 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x31 | XObject | X0 | p7 | - | fill_image | yes |  | raw | SoftMask |  | 16x16 | 8 | 28.80 | 28.80 |
| 1 | 1 | x33 | XObject | X1 | p7 | - | fill_image | yes |  | raw | ExplicitMask |  | 16x16 | 8 | 28.80 | 28.80 |
| 2 | 2 | x34 | XObject | X2 | p7 | - | fill_image | yes |  | raw | ColorKey |  | 16x16 | 8 | 28.80 | 28.80 |
| 3 | 3 | x35 | XObject | X3 | p7 | - | fill_image_mask | yes |  | raw | Stencil |  | 8x8 | 1 | 14.40 | 14.40 |
| 4 | 4 | x36 | XObject | X4 | p7 | - | fill_image_mask | yes |  | raw | Stencil | interpolate,decode | 8x8 | 1 | 14.40 | 14.40 |
| 5 | 5 | x37 | XObject | X5 | p7 | - | fill_image | yes |  | raw | None | interpolate,decode,intent | 16x16 | 8 | 28.80 | 28.80 |
| 6 | 6 | x38 | XObject | X6 | p7 | - | fill_image | yes |  | raw | None |  | 4x4 | 16 | 7.20 | 7.20 |
| 7 | 7 | x39 | XObject | X7 | p7 | - | fill_image | yes |  | raw | None |  | 16x16 | 1 | 28.80 | 28.80 |
| 8 | 8 | x40 | XObject | X8 | p7 | - | fill_image | yes |  | raw | None |  | 4x4 | 8 | 7.20 | 7.20 |
| 9 | 9 | x41 | XObject | X9 | p7 | - | fill_image | yes |  | raw | None |  | 4x4 | 8 | 7.20 | 7.20 |
| 10 | 10 | x42 | XObject | X10 | p7 | - | fill_image | yes |  | raw | None |  | 4x4 | 8 | 7.20 | 7.20 |
- clip_image_mask use: key x31 origin MaskOf(XObject) (other)
- clip_image_mask use: key x33 origin MaskOf(XObject) (other)
- clip_image_mask use: key x35 origin XObject (operator image)

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| smask | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 28.8/28.8 vs 28.8/28.8 | 28.800 vs 28.800 | match (0.0e+00) |
| explicit-mask | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 28.8/28.8 vs 28.8/28.8 | 28.800 vs 28.800 | match (0.0e+00) |
| colorkey | 1 | 2 | recorded obj 2 | ok | ok | ok | ok | 28.8/28.8 vs 28.8/28.8 | 28.800 vs 28.800 | match (0.0e+00) |
| stencil | 1 | 3 | recorded obj 3 | ok | ok | ok | ok | 14.4/14.4 vs 14.4/14.4 | 14.400 vs 14.400 | match (0.0e+00) |
| stencil-decode-interp | 1 | 4 | recorded obj 4 | ok | ok | ok | ok | 14.4/14.4 vs 14.4/14.4 | 14.400 vs 14.400 | match (0.0e+00) |
| intent-decode-interp | 1 | 5 | recorded obj 5 | ok | ok | ok | ok | 28.8/28.8 vs 28.8/28.8 | 28.800 vs 28.800 | match (0.0e+00) |
| 16bpc | 1 | 6 | recorded obj 6 | ok | ok | ok | ok | 7.2/7.2 vs 7.2/7.2 | 7.200 vs 7.200 | match (0.0e+00) |
| 1bit-gray | 1 | 7 | recorded obj 7 | ok | ok | ok | ok | 28.8/28.8 vs 28.8/28.8 | 28.800 vs 28.800 | match (0.0e+00) |
| indexed | 1 | 8 | recorded obj 8 | ok | ok | ok | ok | 7.2/7.2 vs 7.2/7.2 | 7.200 vs 7.200 | match (0.0e+00) |
| lab | 1 | 9 | recorded obj 9 | ok | ok | ok | ok | 7.2/7.2 vs 7.2/7.2 | 7.200 vs 7.200 | match (0.0e+00) |
| separation | 1 | 10 | recorded obj 10 | ok | ok | ok | ok | 7.2/7.2 vs 7.2/7.2 | 7.200 vs 7.200 | match (0.0e+00) |
| stencil-with-pattern-fill | ? | - | no device callback | | | | | | | |

## page 8 `nested_forms`

objects 4; recorded images 4; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_form F1 x47 d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_form F2 x46 d2 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Im d3 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_form F2 x46 d2 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Im d3 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_form F1 x47 d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_form F2 x46 d2 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Im d3 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_form F2 x46 d2 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Im d3 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x45 | XObject | Im | f46 | 47>46 | fill_image | yes |  | raw | None |  | 10x10 | 8 | 18.00 | 18.00 |
| 1 | 1 | x45 | XObject | Im | f46 | 47>46 | fill_image | yes |  | raw | None |  | 10x10 | 8 | 18.00 | 18.00 |
| 2 | 2 | x45 | XObject | Im | f46 | 47>46 | fill_image | yes |  | raw | None |  | 10x10 | 8 | 18.00 | 18.00 |
| 3 | 3 | x45 | XObject | Im | f46 | 47>46 | fill_image | yes |  | raw | None |  | 10x10 | 8 | 18.00 | 18.00 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| f1-first-f2-a | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 18.0/18.0 vs 18.0/18.0 | 18.000 vs 18.000 | match (0.0e+00) |
| f1-first-f2-b | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 18.0/18.0 vs 18.0/18.0 | 18.000 vs 18.000 | match (0.0e+00) |
| f1-again-f2-a | 1 | 2 | recorded obj 2 | ok | ok | ok | ok | 18.0/18.0 vs 18.0/18.0 | 18.000 vs 18.000 | match (0.0e+00) |
| f1-again-f2-b | 1 | 3 | recorded obj 3 | ok | ok | ok | ok | 18.0/18.0 vs 18.0/18.0 | 18.000 vs 18.000 | match (0.0e+00) |

## page 9 `pattern`

objects 0; recorded images 0; not recorded 2; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image PI d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [BI  d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
- not recorded (clipped-away): key x49 origin XObject device fill_image ptr yes
- not recorded (clipped-away): key i:?:0 origin Inline device fill_image ptr yes

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| tile-xobject | ? | 0 | callback, scanner dropped it (clipped-away) | x49 | | | | | | |
| tile-inline | ? | 1 | callback, scanner dropped it (clipped-away) | i:?:0 | | | | | | |

## page 10 `annotations`

objects 2; recorded images 2; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_form  x53 d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_image AI d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_form  x54 d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] [Do_image AI d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x52 | XObject | AI | f53 | 53 | fill_image | yes |  | raw | None |  | 10x10 | 8 | 14.40 | 14.40 |
| 1 | 1 | x52 | XObject | AI | f54 | 54 | fill_image | yes |  | raw | None |  | 10x10 | 8 | 18.00 | 18.00 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| stamp-appearance | ? | 0 | recorded obj 0 | ok | ok | ok | ok | 14.4/14.4 vs 14.4/14.4 | 14.400 vs 14.400 | match (0.0e+00) |
| widget-appearance | ? | 1 | recorded obj 1 | ok | ok | ok | ok | 18.0/18.0 vs 18.0/18.0 | 18.000 vs 18.000 | match (0.0e+00) |

## page 11 `ocg`

objects 2; recorded images 2; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 1; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image Von d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Plain d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Plain d1 fill=0 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x60 | XObject | Von | p11 | - | fill_image | yes |  | raw | None |  | 10x10 | 8 | 24.00 | 24.00 |
| 1 | 1 | x62 | XObject | Plain | p11 | - | fill_image | yes |  | raw | None |  | 10x10 | 8 | 24.00 | 24.00 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| xobject-oc-visible | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 24.0/24.0 vs 24.0/24.0 | 24.000 vs 24.000 | match (0.0e+00) |
| xobject-oc-hidden | 0 | - | no device callback | | | | | | | |
| mc-visible | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 24.0/24.0 vs 24.0/24.0 | 24.000 vs 24.000 | match (0.0e+00) |
| mc-hidden | 0 | - | no device callback | | | | | | | |

## page 12 `type3`

objects 1; recorded images 0; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| glyph-inline-stencil | ? | - | no device callback | | | | | | | |

## page 13 `userunit`

objects 1; recorded images 1; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image U d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x67 | XObject | U | p13 | - | fill_image | yes | FlateDecode | flate | None |  | 200x200 | 8 | 72.00 | 72.00 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| userunit2-100x100-uu | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 72.0/72.0 vs 72.0/72.0 | 72.000 vs 72.000 | match (0.0e+00) |

## page 14 `cropbox_origin`

objects 2; recorded images 2; not recorded 1; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image A d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x5 | XObject | M | p14 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.40 |
| 1 | 1 | x4 | XObject | A | p14 | - | fill_image | yes | FlateDecode | flate | None |  | 300x300 | 8 | 216.00 | 216.00 |
- not recorded (clipped-away): key x4 origin XObject device fill_image ptr yes

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| marker-in-crop | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 2.4/2.4 vs 2.4/2.4 | 2.400 vs 2.400 | match (0.0e+00) |
| half-outside-crop | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 216.0/216.0 vs 216.0/216.0 | 216.000 vs 216.000 | match (0.0e+00) |
| fully-outside-crop | ? | 2 | callback, scanner dropped it (clipped-away) | x4 | | | | | | |

| marker placement | TL(red) | TR(green) | BL(blue) | BR(yellow) | verdict |
|---|---|---|---|---|---|
| marker-in-crop | red ok | green ok | blue ok | yellow ok | PASS |

## page 15 `rotate90`

objects 2; recorded images 2; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image M d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x5 | XObject | M | p15 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.40 |
| 1 | 1 | x5 | XObject | M | p15 | - | fill_image | yes |  | raw | None |  | 2x2 | 8 | 2.40 | 2.40 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| marker-rotate90 | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 2.4/2.4 vs 2.4/2.4 | 2.400 vs 2.400 | match (0.0e+00) |
| marker-rotate90-mirrored | 1 | 1 | recorded obj 1 | ok | ok | ok | ok | 2.4/2.4 vs 2.4/2.4 | 2.400 vs 2.400 | match (0.0e+00) |

| marker placement | TL(red) | TR(green) | BL(blue) | BR(yellow) | verdict |
|---|---|---|---|---|---|
| marker-rotate90 | red ok | green ok | blue ok | yellow ok | PASS |
| marker-rotate90-mirrored | red ok | green ok | blue ok | yellow ok | PASS |

## page 16 `clip_softmask`

objects 2; recorded images 2; not recorded 2; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image C d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image C d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image C d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image MI d2 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x71 | XObject | C | p16 | - | fill_image | yes |  | raw | None |  | 20x20 | 8 | 36.00 | 36.00 |
| 1 | 1 | x71 | XObject | C | p16 | - | fill_image | yes |  | raw | None |  | 20x20 | 8 | 36.00 | 36.00 |
- not recorded (clipped-away): key x71 origin XObject device fill_image ptr yes
- not recorded (inside-soft-mask-definition): key x71 origin XObject device fill_image ptr yes

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| clipped-away | ? | 0 | callback, scanner dropped it (clipped-away) | x71 | | | | | | |
| half-clipped | 1 | 1 | recorded obj 0 | ok | ok | ok | ok | 36.0/36.0 vs 36.0/36.0 | 36.000 vs 36.000 | match (0.0e+00) |
| softmask-definition-image | ? | 2 | callback, scanner dropped it (inside-soft-mask-definition) | x71 | | | | | | |
| under-softmask | ? | 3 | recorded obj 1 | ok | ok | ok | ok | 36.0/36.0 vs 36.0/36.0 | 36.000 vs 36.000 | match (0.0e+00) |

## page 17 `reuse_a`

objects 1; recorded images 1; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image S d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x3 | XObject | S | p17 | - | fill_image | yes | FlateDecode | flate | None |  | 20x20 | 8 | 48.00 | 48.00 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| shared-S | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 48.0/48.0 vs 48.0/48.0 | 48.000 vs 48.000 | match (0.0e+00) |

## page 18 `reuse_b`

objects 1; recorded images 1; not recorded 0; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image S d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x3 | XObject | S | p18 | - | fill_image | yes | FlateDecode | flate | None |  | 20x20 | 8 | 48.00 | 48.00 |

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| shared-S | 1 | 0 | recorded obj 0 | ok | ok | ok | ok | 48.0/48.0 vs 48.0/48.0 | 48.000 vs 48.000 | match (0.0e+00) |

## page 19 `broken`

objects 3; recorded images 3; not recorded 1; clip_image_mask uses 0; unattributed callbacks 0; operators without callback 0; operators with >1 callback 0; scanner equivalence control=equal wrapped=equal

operators: [Do_image Bad d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Bpc7 d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Short d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] [Do_image Bad d1 fill=1 mask=0 clip=0 clipOfMask=0 other=0] 

| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |
|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|
| 0 | 0 | x78 | XObject | Bad | p19 | - | fill_image | yes | FlateDecode | flate | None |  | 10x10 | 8 | 18.00 | 18.00 |
| 1 | 1 | x81 | XObject | Bpc7 | p19 | - | fill_image | yes |  | raw | None |  | 10x10 | 7 | 36.00 | 36.00 |
| 2 | 2 | x83 | XObject | Short | p19 | - | fill_image | yes |  | raw | None |  | 10x10 | 8 | 36.00 | 36.00 |
- not recorded (clipped-away): key x78 origin XObject device fill_image ptr yes

| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |
|---|---|---:|---|---|---|---|---|---|---|---|
| corrupt-flate-data | ? | 0 | recorded obj 0 | ok | ok | ok | ok | 18.0/18.0 vs 18.0/18.0 | 18.000 vs 18.000 | match (0.0e+00) |
| negative-width | ? | - | no device callback | | | | | | | |
| missing-height | ? | - | no device callback | | | | | | | |
| invalid-bpc-7 (obs-diff) | ? | 1 | recorded obj 1 | ok | ok | ok | ok | 36.0/36.0 vs inf/inf | 36.000 vs inf | match (0.0e+00) |
| unknown-colorspace | ? | - | no device callback | | | | | | | |
| short-stream (obs-diff) | ? | 2 | recorded obj 2 | ok | ok | ok | ok | 36.0/36.0 vs inf/inf | 36.000 vs inf | match (0.0e+00) |
| float-overflow-matrix | ? | 3 | callback, scanner dropped it (clipped-away) | x78 | | | | | | |

# Summary

- expectation rows checked: 82 (strict ok: 59, observational rows: 23)
- in-order identity match for rows with callbacks=1: 57/57
- per-axis PPI (scanner) vs generator reference within 0.5%: 63/65, max rel err 7.064e-08
- worst-direction PPI (stable method on observed device CTM) vs generator reference within 0.5%: 63/65, max rel err 1.391e-08
- device CTM vs generator matrix x MuPDF page transform: 65/65 match, max abs delta 0.000e+00
- marker orientation by rendered pixels: 12/12 placements pass (0 with sample points outside the page)
- UserUnit honoured by MuPDF (scanner ppi matches generator incl. UserUnit)
- hard failures: 0
