# `pd-xray-cwl_pbso4_combined` -- FullProf verification project

**Authored**, not inherited: one laboratory X-ray pattern calculation of PbSO4 with the Cu Kα doublet, monochromator polarization, cylinder absorption and asymmetric peaks together. The structure, scale, wavelengths, `Ratio`, `Cthm` and `Wdt` are those of `pd-xray-cwl_pbso4-lab_round-robin`. Chosen for this calculation: the pseudo-Voigt with one width and one mixing (`Npr` 5; U, V, W 0.065374, -0.102354, 0.047897 and `Shape1` 0.625, close to the widths and mixing of that folder's TCH profile), `muR` 0.9 as in `pd-xray-cwl_lif_doublet-absorption-polarization`, and the four asymmetry coefficients of `pd-neut-cwl_yalo3-al2o3_combined`.

The round robin's own coefficients (`Asy1` -0.41356, `Asy3` 1.26777) were tried first and not kept: with this profile they make the calculated peaks negative above 145°, where FullProf and EasyDiffraction treat them differently.

Every parameter is fixed. `Job` is 2, a pattern calculation: FullProf reads no data file, so the folder has no `.dat`, and the grid is the one the `.pcr` declares. The background is zero, so the `Icalc` of the `.prf` is the Bragg profile alone and there is no `.bac`.

## Occupancy convention

Every `Occ` is **site occupancy x site multiplicity / general multiplicity**.

| phase | group | site | m / M | site occupancy | `.pcr` Occ |
| --- | --- | --- | --- | --- | --- |
| 1 | `P n m a` | `Pb` | 4 / 8 | 1 | 0.50000 |
| 1 | `P n m a` | `S` | 4 / 8 | 1 | 0.50000 |
| 1 | `P n m a` | `O1` | 4 / 8 | 1 | 0.50000 |
| 1 | `P n m a` | `O2` | 4 / 8 | 1 | 0.50000 |
| 1 | `P n m a` | `O3` | 8 / 8 | 1 | 1.00000 |

## Reproduce

FullProf.2k 8.40 (Feb2026-ILL), `fp2k` sha256 `b8cb5cdb00ef55f2fef9004ef070324a459f2fcc92ad5c4613f2ea06118c9f1f`, run on 2026-12-22: `printf 'pbso4\n\n' | fp2k` in a copy of this folder. No test runs FullProf.

## Files (sha256)

- `pbso4.pcr` `c1714998cecc42dee1b2c8f811387f75f31865e4c86869a47d69bb22fdfd4e3d`
- `pbso4.prf` `df0a26eb587bfe4fb6d43b0724233589b3e4d6a3803f2b5c7788991e29d70c55`
- `pbso4.sum` `d2989afdc0596b4b40bd960b84c8c57eca8243588d55d2f8e2d5f17623ffbb25`

## Evidence

```json
{
  "schema": "fullprof-evidence-1",
  "site_occupancies": {
    "1:Pb": 1.0,
    "1:S": 1.0,
    "1:O1": 1.0,
    "1:O2": 1.0,
    "1:O3": 1.0
  },
  "start_site_occupancies": {
    "1:Pb": 1.0,
    "1:S": 1.0,
    "1:O1": 1.0,
    "1:O2": 1.0,
    "1:O3": 1.0
  },
  "old_scales": [
    0.0004703142
  ],
  "new_scales": [
    0.0004703142
  ]
}
```
