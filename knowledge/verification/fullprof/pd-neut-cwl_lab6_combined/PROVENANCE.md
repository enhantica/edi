# `pd-neut-cwl_lab6_combined` -- FullProf verification project

**Authored**, not inherited: one pattern calculation of LaB6 with every correction that the single-feature LaB6, LBCO and Y2O3 projects check one at a time. The wavelength, scale, widths, asymmetry, absorption and boron position are those of `pd-neut-cwl_lab6-11b-echidna_tch-fcj`; the preferred orientation (`Nor = 1`, `Pref1 = 1.2`, `Pref2 = 0.3`, axis [0 0 1]) is that of `pd-neut-cwl_lbco-hrpt_preferred-orientation`. The β tensors were chosen for this calculation, about B = 0.48 Å² for La and 0.31 to 0.62 Å² for B, within what each site's symmetry allows (`m-3m` for La, `4mm` along x for B).

Every parameter is fixed. `Job` is 3, a pattern calculation: FullProf reads no data file, so the folder has no `.dat`, and the grid is the one the `.pcr` declares. The background is zero, so the `Icalc` of the `.prf` is the Bragg profile alone and there is no `.bac`.

`lab6_symmetric` is the same input with `S_L` and `D_L` at zero, run the same way. It shows how much of the difference between the programs comes from the asymmetry.

## Occupancy convention

Every `Occ` is **site occupancy x site multiplicity / general multiplicity**.

| phase | group | site | m / M | site occupancy | `.pcr` Occ |
| --- | --- | --- | --- | --- | --- |
| 1 | `P m -3 m` | `La` | 1 / 48 | 1 | 0.02083 |
| 1 | `P m -3 m` | `B` | 6 / 48 | 1 | 0.12500 |

## Reproduce

FullProf.2k 8.40 (Feb2026-ILL), `fp2k` sha256 `b8cb5cdb00ef55f2fef9004ef070324a459f2fcc92ad5c4613f2ea06118c9f1f`, run on 2026-12-22: `printf 'lab6\n\n' | fp2k` in a copy of this folder. No test runs FullProf.

## Files (sha256)

- `lab6.pcr` `f6d335f0058d9c898a1a3e350816d434ea0206ada15cd3a8d2aec08f29b3f9e9`
- `lab6.prf` `6011e33e5307a670d35f3b43582b39237b587984eb4ca9c006265173ae5ad958`
- `lab6.sum` `177e4b7bc49f03a4f8f04004cf8bc3b8bc5b0c16a4bd66be75381915eb5b7813`
- `lab6_symmetric.pcr` `3aec7e9cc1e61215fb5b8fba9d0d04365f79d29710e70e8999ece85ffbbc2c03`
- `lab6_symmetric.prf` `8aaecc87d263a6f6ada4510a11b24dfbc086c111cf3b6df1b9bb9da87e7e383b`
- `lab6_symmetric.sum` `7cda71b1b90eb753e9dfb8302c07a4c861e17d831a67ddff8eaba22d8be9f6ab`

## Evidence

```json
{
  "schema": "fullprof-evidence-1",
  "site_occupancies": {
    "1:La": 1.0,
    "1:B": 1.0
  },
  "start_site_occupancies": {
    "1:La": 1.0,
    "1:B": 1.0
  },
  "old_scales": [
    141.0701
  ],
  "new_scales": [
    141.0701
  ]
}
```
