# pd-neut-tof_ferrite-austenite-beer_joint — provenance

Ferrite and austenite (two Fe phases) against the two BEER (ESS) time-of-flight banks `expt_s2` and `expt_n2`,
fitted jointly.

## Starting values

The starting model is the owner's FullProf project, kept in
`knowledge/fitting/fullprof/pd-neut-tof_duplex-beer_pseudo-voigt/` (`owner-input.inp` is the original `.pcr`; that
folder's `PROVENANCE.md` names every file's sha256). FullProf pattern 1 is the S2 bank and pattern 2 the N2 bank.
The data are the same files FullProf read. Every value below is the `.pcr`'s own number, free where its code is
non-zero:

| edi | FullProf |
| --- | --- |
| `_instrument.calib_d_to_tof_offset`, `_linear` | `Zero` (free), `Dtt1` (fixed), per pattern |
| `_instrument_profile.broad_gauss_sigma_0`, `_1`, `_2` | `Sigma-0`, `Sigma-1`, `Sigma-2`: both use the variance `sigma2 d^4 + sigma1 d^2 + sigma0` |
| `_instrument_profile.broad_lorentz_gamma_0` | `Gamma-0` |
| `_peak_profile.cutoff_widths` | `Wdt`, 12 |
| `_linked_structure.scale` | each phase's `Scale` in that pattern |
| `_atom_site.adp_iso` | `Biso`, 1.71513 |
| `_atom_site.occupancy` | 1: a `.pcr` `Occ` is occupancy x site multiplicity / general multiplicity (2/96, 4/192) |
| background points | the 31 points of each pattern; the last is fixed, as in the `.pcr` |
| excluded regions | the `.pcr`'s ranges and the measured-range boundary at 40158.2305 µs. N2 also excludes the observation at 40221.938961890162 µs, which has zero uncertainty in the original FullProf input `Duplex_in_HR_for_IRF_N2.dat`. The embedded row has the import fallback uncertainty of 1. The single-point exclusion retains the row and uses the same fitted observations as the FullProf reference. |
| `_scattering_source.neutron_scattering_length` | `sears1992`, FullProf's own table |

FullProf shares one B iso between the two Fe sites (code 81). The project declares the same tie as a constraint,
`biso_austenite = biso_ferrite` in `analysis.edi`: ferrite's B iso is free and austenite's follows it, so the fit
has FullProf's 75 free parameters.

One thing differs: FullProf ties the peak widths of the two phases within a pattern with shared codes. edi has one
set per bank, so the project takes phase 1's (ferrite) values, which differ from austenite's by at most 0.02 %.

## Historical check run before the N2 single-point exclusion

`python -m edi fit <copy> --dry --report machine --verbosity full`: `status=done`, `n_free=75`,
`n_points_fitted=5642`, `iterations=3`, `reduced_chi_square=6.925333048`, `rwp=0.0714737332`, under a second.
FullProf's fit of the same project prints Rwp 7.20 % (S2) and 7.06 % (N2) over all non-excluded points.

Every fitted value is within FullProf's standard uncertainty of FullProf's own; the largest difference is bank N2's
first background point, -0.0174 against 0.025(129), 0.33 of its uncertainty, and the shared B iso is 1.7153 against
1.715(16). The tie holds in every step of the fit, as in FullProf; the earlier pins (`reduced_chi_square=6.925059031`,
`rwp=0.07147231917`) came from fits that applied it only to the result.

## expected.json

| quantity | kind | source |
| --- | --- | --- |
| `n_free` | reference | the `.pcr`'s 75 refined parameters |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | the check run above |

The fitted values are compared with FullProf's, within FullProf's standard uncertainties, by edi's FullProf
agreement test.

## Pins re-taken with crysta build-3fcc7925

crysta build-3fcc7925 adds the tails of time-of-flight reflections centred just outside the measured range, and
resumes a descent whose final polish shows it had not converged. Both move this fit, so its regression pins were
re-taken from `python -m edi fit` with that build. Reference values are unchanged.

| run | quantity | before | after |
| --- | --- | --- | --- |
| default | `rwp` | 0.0714737332 | 0.0714737367 |

**Re-pinned 2026-11-04.** The project declares the Shift/s.u. stop rule (`_minimizer.stop_rule shift_su`, 0.1; the χ²
change still ends a fit when it passes first), as every example does. Pins retaken with `python -m edi fit --report
machine` linked against crysta `609586d9`, `OMP_NUM_THREADS=1`: iterations 3 → 2.

**Re-pinned 2026-11-11.** The default descent now runs fast descent and the ladder for three iterations each from the
start and continues with the one at the lower χ². Measured with `python -m edi fit --report machine --verbosity full`
linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: iterations 2 → 1. No `reference` value moved.

## Check run with the matched N2 observation set

`python -m edi fit <copy> --dry --report machine`, with the pinned SDK and `OMP_NUM_THREADS=1`, reports
`n_points_fitted=5641`, `n_free=75`, `iterations=1`, `reduced_chi_square=6.926577942` and `rwp=0.07147373667`.
That value was halved: the two banks each weigh 0.5, and the reduced chi-square was scaled by those weights. With
the weights no longer scaling it, the regression pin is `reduced_chi_square=13.853155884` (`expected.json`), close to
FullProf's own 14.1 (S2) and 13.5 (N2). The FullProf reference values remain as recorded above.

## Experiment and banks

The BEER experiment is stored in `project/experiments/beer.edi`. Its bank blocks are
`expt_n2`, `expt_s2`. Their block IDs still identify the bank-specific settings
and parameters in the analysis and fit results.
