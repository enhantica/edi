# `pd-neut-cwl_yalo3-al2o3_combined` -- FullProf verification project

**Authored**, not inherited: one pattern calculation of YAlO3 and corundum with one profile for both phases. The cells, the YAlO3 coordinates and scale, the widths, the mixing and the asymmetry are those of `pd-neut-cwl_yalo3-al2o3-spodi`. Chosen for this calculation: the corundum coordinates (Al z = 0.3522, O x = 0.3063) and scale (6, so that the second phase shows), one Biso of 0.35 Å² for Y and every Al, one of 0.50 Å² for every O, no absorption and `AsyLim` 180.

Every parameter is fixed. `Job` is 3, a pattern calculation: FullProf reads no data file, so the folder has no `.dat`, and the grid is the one the `.pcr` declares. The background is zero, so the `Icalc` of the `.prf` is the Bragg profile alone and there is no `.bac`.

## Occupancy convention

Every `Occ` is **site occupancy x site multiplicity / general multiplicity**.

| phase | group | site | m / M | site occupancy | `.pcr` Occ |
| --- | --- | --- | --- | --- | --- |
| 1 | `P b n m` | `Y` | 4 / 8 | 1 | 0.50000 |
| 1 | `P b n m` | `Al` | 4 / 8 | 1 | 0.50000 |
| 1 | `P b n m` | `O1` | 4 / 8 | 1 | 0.50000 |
| 1 | `P b n m` | `O2` | 8 / 8 | 1 | 1.00000 |
| 2 | `R -3 c` | `Al1` | 12 / 36 | 1 | 0.33333 |
| 2 | `R -3 c` | `O1` | 18 / 36 | 1 | 0.50000 |

## Reproduce

FullProf.2k 8.40 (Feb2026-ILL), `fp2k` sha256 `b8cb5cdb00ef55f2fef9004ef070324a459f2fcc92ad5c4613f2ea06118c9f1f`, run on 2026-12-22: `printf 'yap\n\n' | fp2k` in a copy of this folder. No test runs FullProf.

## Files (sha256)

- `yap.pcr` `50d9a50a3abc2ce2e5437b6301360c29d2e887a02cc3b8056e2356bbb8c19f65`
- `yap.prf` `90e689d573b71304d12062abdd2beeff5d91e152a6ef7fa65d752c900286c7fe`
- `yap.sum` `be1c4e271642a908b233e890a5d110dd5943ce484ff91e33069b82cec1eb7bcd`

## Evidence

```json
{
  "schema": "fullprof-evidence-1",
  "site_occupancies": {
    "1:Y": 1.0,
    "1:Al": 1.0,
    "1:O1": 1.0,
    "1:O2": 1.0,
    "2:Al1": 1.0,
    "2:O1": 1.0
  },
  "start_site_occupancies": {
    "1:Y": 1.0,
    "1:Al": 1.0,
    "1:O1": 1.0,
    "1:O2": 1.0,
    "2:Al1": 1.0,
    "2:O1": 1.0
  },
  "old_scales": [
    27.89635,
    6.0
  ],
  "new_scales": [
    27.89635,
    6.0
  ]
}
```
