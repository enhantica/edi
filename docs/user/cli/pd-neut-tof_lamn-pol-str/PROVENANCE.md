# pd-neut-tof_lamn-pol-str — provenance

LaMnO₃ (Pbnm) against time-of-flight neutron powder data from the POLARIS backscattering bank, with anisotropic
Stephens strain: the CLI project for per-phase strain coefficients on time of flight. Registered **executing**.

## Sources

- **Model:** FullProf's `lamn_pol_str.pcr` (sha256 `ca5f36c7cf992102e570ace234256ed5c658ee227ee2d381773ba51288310ef0`),
  one of FullProf's LaMnO₃ test files. It is not in the FullProf 8.50 `Examples/` folder; the archive the copy came
  from was not recorded. A CRLF copy among FullProf's test files differs only in the last digit of a few values.
- **Data:** `lamn_pol.dat`, the same file as the FullProf 8.50 `Examples/lamn_pol.dat` (sha256
  `8228dc184ac516b78a71f858ec6a503f4fba33cc1726d6cbd60dcb97ac841c4b`). Its rows carry two trailing flag columns, all
  `1 0`, which edi's reader does not take; the project and the FullProf run read the TOF, intensity and σ columns
  only. The project embeds those points unchanged.
- **The start:** every value of the `.pcr`, read by edi's FullProf import. Its free set is the `.pcr`'s, less the
  extinction: cell, the free coordinates and Biso of every site, scale, zero shift, Sig-2, Sig-1, Gam-1, the absorption
  coefficient, the six background coefficients and the Stephens terms S040, S004 and S022 (29 parameters). The
  `.pcr`'s S values are in FullProf's units; edi's are 8 ln 2 · 10⁻⁸ times those, in Å⁻⁴ (FullProf's time-of-flight `Str=1` is
  the constant-wavelength form in d*, measured with `fp2k` for edi's importer).

**Two stated changes,** both made in the project and in the FullProf run below, so they compare the same model:

- **Weighting:** `Iwg 1` (maximum likelihood) → `0` (least squares), the weighting edi fits with.
- **Extinction:** FullProf's time-of-flight extinction 261.43 (free) is fixed at 0; edi does not read FullProf's
  time-of-flight extinction.

The minimizer's iteration limit is 30, as in the FullProf run (the import takes the `.pcr`'s NCY 5).

## The FullProf run (`fullprof/`)

FullProf 8.50, `~/Applications/fullprof/fp2k`, run once at authoring time and never by a test:
`printf 'lamn_pol_str\nlamn_pol\n\n' | fp2k` in a copy holding the edited `.pcr` and the three-column `lamn_pol.dat`,
with NCY 30 and `Pcr 1 → 2` so it writes the refined file as `lamn_pol_str.new`. `fullprof/` holds that input, the
`.new` and the `.sum`. Converged (EPS 0.2), Rwp 3.46 %, χ² 8.43. Output `.prf` sha256
`0462772a90998134a79714bd534b3bae804f8836fe39e086b6527b52c3ed4372`.

## Check run

`python -m edi fit <copy> --dry --report machine --verbosity full`: `status=done`, `n_free=29`,
`n_points_fitted=3051`, `iterations=3`, `reduced_chi_square=6.87865319`, `rwp=0.03403698787`. Every free value is
within 1.14 of FullProf's σ (largest: La y), S040 11.7(28) against FullProf's 11.1(31), S004 0.06(71) against
−0.08(79) and S022 9.4(36) against 11.9(40), in 10⁻⁹ Å⁻⁴ (edi reported them in 4·10⁻¹² Å⁻⁴ then).

## Why not FullProf's `lamn_pol_size`

Its sibling `lamn_pol_size.pcr` adds Size-Model 18 (mmm spherical harmonics). Its harmonic coefficients, as given and
as FullProf refines them (Y00 −0.269), make the size breadth negative along part of the sphere, (9 3 1) for one;
FullProf adds that negative breadth to the instrument's Lorentzian width. edi refuses a negative size breadth rather
than clamp it, so that model has no edi counterpart and is not a project.

## expected.json

FullProf references (`kind: reference`): n_free; Rwp within 2 %; every free value except the background within twice
FullProf's σ (two engines' σ; the largest difference is 1.14 σ). Regression pins from the check run: iterations,
points fitted and reduced χ².
