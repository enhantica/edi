# `pd-neut-tof_si_combined` -- FullProf verification project

**Authored**, not inherited: one pattern calculation of silicon with the parameters of `pd-neut-tof_si-sepd_jorgensen-von-dreele-size-strain`. There the size and strain broadening is folded into the width coefficients; here FullProf gets it in its own fields (`Iso-GStrain = 5`, `Iso-GSize = 20`, `Iso-LorStrain = 1`, `Iso-LorSize = 2`), with the instrument widths reduced by the same amounts. The range is 3000 to 29000 µs with two regions excluded inside it, 9000 to 10000 and 16000 to 18000 µs, and there is no absorption.

Every parameter is fixed. `Job` is -3, a pattern calculation: FullProf reads no data file, so the folder has no `.dat`, and the grid is the one the `.pcr` declares. The background is zero, so the `Icalc` of the `.prf` is the Bragg profile alone and there is no `.bac`.

## Occupancy convention

Every `Occ` is **site occupancy x site multiplicity / general multiplicity**.

| phase | group | site | m / M | site occupancy | `.pcr` Occ |
| --- | --- | --- | --- | --- | --- |
| 1 | `F d -3 m` | `Si` | 8 / 192 | 1 | 0.04167 |

## Reproduce

FullProf.2k 8.40 (Feb2026-ILL), `fp2k` sha256 `b8cb5cdb00ef55f2fef9004ef070324a459f2fcc92ad5c4613f2ea06118c9f1f`, run on 2026-12-22: `printf 'si\n\n' | fp2k` in a copy of this folder. No test runs FullProf.

## Files (sha256)

- `si.pcr` `5f62f98f52b8aee63e17c8190f12bc7380002a29b37944b5a01147c89e13dab1`
- `si.prf` `c0338e6e77b334ace100df6afe53eddc0398134d7e6ca87b90c28655d71f1fe7`
- `si.sum` `d8ffe8142e4dd76f3d27e044e59196cdc57e830d860253e4a6b65a345d3db96b`

## Evidence

```json
{
  "schema": "fullprof-evidence-1",
  "site_occupancies": {
    "1:Si": 1.0
  },
  "start_site_occupancies": {
    "1:Si": 1.0
  },
  "old_scales": [
    388.8488
  ],
  "new_scales": [
    388.8488
  ]
}
```
