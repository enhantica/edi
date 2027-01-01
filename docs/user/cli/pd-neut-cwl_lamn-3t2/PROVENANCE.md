# pd-neut-cwl_lamn-3t2 — provenance

LaMnO₃ (Pbnm) against constant-wavelength neutron powder data from 3T2 (LLB), with anisotropic Stephens strain: the
CLI project for per-phase strain coefficients. Registered **executing**.

## Sources

- **Model and data:** FullProf's example `lamn_str.pcr` with its data `lamn_3t2.dat` (FullProf 8.50 distribution,
  `Examples/`; sha256 `ad25a314027e39082f55454eeac3e86aee9f2446d754211469ceb2d1fbcb181a` and
  `ca382a76170613ffb5e408e7c670e541448ff392daeaa083a1050371c866305b`), read by edi's FullProf import. The project
  embeds the data's points unchanged.
- **The start:** every value of that `.pcr`, which records FullProf's converged state (global χ² 2.19). The free set
  is the `.pcr`'s: cell, the free coordinates and Biso of every site, scale, zero shift, U, V, W, Y, the six background
  coefficients and the one free Stephens term S040 (27 parameters). The `.pcr`'s S040 is 0.119466 in FullProf's
  units; edi's Stephens coefficient is 8 ln 2 · 10⁻⁸ times that, 6.624712·10⁻⁹ Å⁻⁴.

**Two stated changes,** both made in the project and in the FullProf run below, so they compare the same model:

- **Weighting:** `Iwg 1` (maximum likelihood) → `0` (least squares), the weighting edi fits with.
- **Asymmetry:** the Bérar–Baldinozzi terms Asy1 0.10255 and Asy2 0.03538 (free) are fixed at 0. edi does not combine
  that asymmetry with the Thompson-Cox-Hastings profile; with AsyLim 35° it acts only on the few peaks below 35°.

## The FullProf run (`fullprof/`)

FullProf 8.50, `~/Applications/fullprof/fp2k`, run once at authoring time and never by a test:
`printf 'lamn_str\nlamn_3t2\n\n' | fp2k` in a copy holding the edited `.pcr` and `lamn_3t2.dat`, with `Pcr 1 → 2`
so it writes the refined file as `lamn_str.new`. `fullprof/` holds that input, the `.new` and the `.sum`. Five cycles,
Rwp 6.25 %, χ² 2.48. Output `.prf` sha256 `1c22e389433ce4b9ad12e3f40f7de9571de9dafcf881e00be92f85a92e6305f2`.

The [fit-quality comparison](../../guides/fit-quality.md) uses a rerun with `Prf` set to `2` for IGOR output. The
fitted `.new` differs only in that output flag. The IGOR profile and its checksum are in
`knowledge/fitting/fullprof/pd-neut-cwl_lamn-3t2/`.

## Check run

`edi fit <copy> --dry --report machine --verbosity full` (edi CLI at `0c3f2cdc4`, crysta `f9f073cee`): `status=done`,
`n_free=27`, `n_points_fitted=2279`, `reduced_chi_square=2.475587971`, `rwp=0.06248144429`. Every coordinate and Biso
is within FullProf's σ, and S040 is 6.51(84)·10⁻⁹ Å⁻⁴ against FullProf's 0.117858(15274), which is
6.54(85)·10⁻⁹ Å⁻⁴ (edi reported 1628.6(209.3) in the unit it had then, 4·10⁻¹² Å⁻⁴). The cell lengths are each about 1σ from FullProf's, in step with the zero shift (edi −0.0102(8)°, FullProf
−0.0096(8)°), which correlates with them.

For the comparison, `edi fit <project> --output <directory> --report machine --verbosity full --cores 4` saves the
fitted curve. The comparison recomputes the agreement factors from the saved intensities and the measured uncertainties.

## expected.json

FullProf references (`kind: reference`): n_free; Rwp within 2 %; every free coordinate and Biso within FullProf's σ;
S040 within FullProf's σ, converted to edi's units; the cell lengths within twice FullProf's σ, for the zero-shift
correlation above. Regression pins from the check run: iterations, points fitted and reduced χ².

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 27 | 27 |
| reduced χ² | 2.476 | 2.476 |
| R<sub>wp</sub> | 6.25 % | 6.25 % |

A second fit from the result changes χ² by less than 0.03 %.
