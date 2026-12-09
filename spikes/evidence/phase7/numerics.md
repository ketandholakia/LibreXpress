# Phase 7.0 numerical spike: 4110 reference cases

Relative error = |computed - reference| / reference; reference = 120-digit decimal.
`class` = computed class equals the reference class (Normal/NearSingular/Collapsed/Invalid).

## stable (selected)

| category | n | max err ppiU | max err ppiV | max err ppiMin | max err ppiMax | class ok |
|---|---:|---:|---:|---:|---:|---:|
| combined | 9 | 2.05e-16 | 1.19e-16 | 1.93e-16 | 1.49e-16 | 9/9 |
| invalid | 6 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 6/6 |
| magnitude | 4 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 4/4 |
| near-singular | 42 | 0.00e+00 | 1.98e-16 | 1.79e-16 | 2.83e-16 | 42/42 |
| non-uniform | 5 | 0.00e+00 | 0.00e+00 | 2.06e-16 | 0.00e+00 | 5/5 |
| random | 3000 | 2.22e-16 | 2.22e-16 | 4.31e-16 | 4.14e-16 | 3000/3000 |
| random-near-singular | 1000 | 2.19e-16 | 2.22e-16 | 4.22e-16 | 4.36e-16 | 1000/1000 |
| reflection | 5 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 5/5 |
| rotation | 12 | 1.58e-16 | 1.58e-16 | 1.58e-16 | 1.58e-16 | 12/12 |
| shear | 14 | 1.12e-16 | 1.97e-16 | 2.55e-16 | 2.50e-16 | 14/14 |
| singular-exact | 6 | 1.86e-16 | 1.86e-16 | 2.08e-16 | 0.00e+00 | 6/6 |
| uniform | 7 | 0.00e+00 | 0.00e+00 | 1.64e-16 | 1.64e-16 | 7/7 |
| **all** | 4110 | 2.22e-16 | 2.22e-16 | 4.31e-16 | 4.36e-16 | 4110/4110 |

worst ppiMin case: 2141:random

## naive-double (plan 5.2 closed form)

| category | n | max err ppiU | max err ppiV | max err ppiMin | max err ppiMax | class ok |
|---|---:|---:|---:|---:|---:|---:|
| combined | 9 | 2.05e-16 | 1.19e-16 | 2.06e-16 | 4.50e-14 | 9/9 |
| invalid | 6 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 6/6 |
| magnitude | 4 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 4/4 |
| near-singular | 42 | 0.00e+00 | 1.98e-16 | 1.97e-16 | inf | 39/42 |
| non-uniform | 5 | 0.00e+00 | 0.00e+00 | 4.57e-16 | 1.09e-11 | 5/5 |
| random | 3000 | 2.22e-16 | 2.22e-16 | 5.25e-16 | 7.45e-05 | 3000/3000 |
| random-near-singular | 1000 | 2.19e-16 | 2.22e-16 | 3.18e-16 | inf | 783/1000 |
| reflection | 5 | 0.00e+00 | 0.00e+00 | 1.58e-16 | 2.63e-16 | 5/5 |
| rotation | 12 | 1.58e-16 | 1.58e-16 | 4.88e-09 | 4.88e-09 | 12/12 |
| shear | 14 | 1.12e-16 | 1.97e-16 | 3.49e-16 | 1.39e-08 | 14/14 |
| singular-exact | 6 | 1.86e-16 | 1.86e-16 | 2.08e-16 | 0.00e+00 | 6/6 |
| uniform | 7 | 0.00e+00 | 0.00e+00 | 1.64e-16 | 1.64e-16 | 7/7 |
| **all** | 4110 | 2.22e-16 | 2.22e-16 | 4.88e-09 | inf | 3890/4110 |

worst ppiMin case: 14:rotation

## naive-float

| category | n | max err ppiU | max err ppiV | max err ppiMin | max err ppiMax | class ok |
|---|---:|---:|---:|---:|---:|---:|
| combined | 9 | 2.05e-16 | 1.19e-16 | 9.15e-08 | 2.16e-05 | 9/9 |
| invalid | 6 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 0.00e+00 | 6/6 |
| magnitude | 4 | 0.00e+00 | 0.00e+00 | 3.41e-08 | 3.41e-08 | 4/4 |
| near-singular | 42 | 0.00e+00 | 1.98e-16 | 6.85e-08 | inf | 24/42 |
| non-uniform | 5 | 0.00e+00 | 0.00e+00 | 2.32e-07 | 1.19e-02 | 5/5 |
| random | 3000 | 2.22e-16 | 2.22e-16 | 9.93e-07 | inf | 2833/3000 |
| random-near-singular | 1000 | 2.19e-16 | 2.22e-16 | 1.45e-07 | inf | 359/1000 |
| reflection | 5 | 0.00e+00 | 0.00e+00 | 2.98e-08 | 8.43e-08 | 5/5 |
| rotation | 12 | 1.58e-16 | 1.58e-16 | 1.52e-08 | 4.36e-08 | 12/12 |
| shear | 14 | 1.12e-16 | 1.97e-16 | 2.02e-07 | inf | 12/14 |
| singular-exact | 6 | 1.86e-16 | 1.86e-16 | 7.86e-08 | 0.00e+00 | 6/6 |
| uniform | 7 | 0.00e+00 | 0.00e+00 | 3.52e-08 | 3.52e-08 | 7/7 |
| **all** | 4110 | 2.22e-16 | 2.22e-16 | 9.93e-07 | inf | 3282/4110 |

worst ppiMin case: 688:random

stable-method class mismatches vs reference: 0
