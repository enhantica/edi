# pd-neut-tof_si-sepd_ikeda-carpenter — provenance

Silicon on SEPD (Argonne), one time-of-flight bank, Ikeda-Carpenter profile (FullProf `Npr 13`). The data and
model are those of [`pd-neut-tof_si-sepd`](../pd-neut-tof_si-sepd/PROVENANCE.md); the profile and its fixed pulse
terms are FullProf's Npr 13 fit of the same data.

## Sources

- **Data:** the 5600 measured points of `pd-neut-tof_si-sepd` (diffraction-lib's dataset `meas-si-sepd`), the same
  points as FullProf's `Examples/arg_si.dat` (vendored as `knowledge/fitting/fullprof/pd-neut-tof_si-sepd_ikeda-carpenter/arg_si_ic.dat`).
  Licence BSD-3-Clause.
- **Model:** as `pd-neut-tof_si-sepd`: Fd-3m (origin choice 2), Si on 8a, bank 2θ 144.845°, DIFC 7476.91 and
  DIFA −1.54 µs/Å² fixed, cut-off 8.2 FWHM.
- **Pulse terms:** α₀ 0, α₁ 0.879, β₀ 21.668488 and κ 75.321373, fixed, from FullProf's fit
  (`knowledge/fitting/fullprof/pd-neut-tof_si-sepd_ikeda-carpenter/arg_si_ic.pcr`).

## The start

| parameter | start | why |
| --- | --- | --- |
| d-to-TOF zero | 0, free | the catalogue's zero-shift rule |
| σ₀, σ₁, γ₁ | 8, 30, 3, free | one significant figure of FullProf's fit (8.41, 33.0, 2.60) |
| α₀, α₁, β₀, κ | 0, 0.879, 21.668488, 75.321373, fixed | FullProf fixes them: freed together with the widths they trade off against σ₁ and γ₁ |
| cell a | 5.431, free | the start of `pd-neut-tof_si-sepd` |
| Si Biso | 0.5, free | the catalogue's displacement rule |
| scale | 600, free | the start of `pd-neut-tof_si-sepd` |
| background | 14 points, flat at 120, free | the points of `pd-neut-tof_si-sepd` |

21 parameters are free.

## Left out

FullProf's fit uses a Fourier-cosine background and an extinction term; edi has neither for time-of-flight powder data,
so this project fits a line-segment background and no extinction. The profile's agreement with FullProf is checked
separately, at FullProf's parameters and with FullProf's exported background.

## Check run

`python -m edi fit <copy> --dry --report machine` (`tools/cli_projects/catalogue_expected.py`): converged in 6
iterations, `n_free=21`, reduced χ² 3.5137, Rwp 6.848 %, about a second. The same data with the Jorgensen-Von Dreele
profile (`pd-neut-tof_si-sepd`) reach reduced χ² 3.6111 and Rwp 6.941 %. `expected.json` holds these as regression pins.
