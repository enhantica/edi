# Ho₂BaCuO₅ D1B mode-fit reference

The input archive is **`FP_tests.zip`**, extracted under `FP_tests/Ho2BaCuO5/CW/`.
These are the Ho₂BaCuO₅ Sequential-Modes exercises distributed by the [ILL FullProf School](https://workshops.ill.fr/event/332/) and listed under [FullProf magnetic structures and symmetry modes](https://fullprof.gitlab-pages.ill.fr/fullprof/documentation.html).

| Control                  | Observations | Temperature |
| ------------------------ | ------------ | ----------- |
| `HoBaCuO-HT_y0modes.pcr` | `hog_62.dat` | 32.08 K     |
| `HoBaCuO-LT_y0modes.pcr` | `hog_14.dat` | 7.79 K      |

The titles and observations come from the archive and the corresponding `.sum` files.
The HT case constrains small magnetic moments from the high-temperature run. The LT
case exercises sizeable changes from the archive start. For example, the LT
`A16_mGM4-` value moves from −5.803996 in the control to −0.612520 with a standard
uncertainty of 0.180596 in the summary.

The captured runs used **FullProf.2k 8.50 (Jun2026-ILL JRC)** on 2026-12-06. These
are the only two input corrections.

1. Replace the Windows separators on the one pattern filename line, for example
   `..\Data-D1B\hog_62.dat` becomes `../Data-D1B/hog_62.dat`. The control keeps
   its original record endings and padding.
1. Copy the archive's `Sequential-Modes/hkl2.hkl` byte for byte to `hkl2_1.hkl`.
   FullProf 8.50 opens that name for the second phase's `Irf=2` reflection list.

Set and export `FULLPROF` to the suite directory containing `fp2k`. Run from
the control directory with the adjacent `Data-D1B` directory in place.

```bash
"$FULLPROF/fp2k" HoBaCuO-HT_y0modes </dev/null
"$FULLPROF/fp2k" HoBaCuO-LT_y0modes </dev/null
```

Run on a disposable directory because FullProf writes the control back. The
committed controls are the inputs captured before execution. Both runs completed
their least-squares cycles and printed the final summary. The saved logs record
the subsequent exit 174 in final output writing. The reference uses the captured
`.sum` values and `.out` basis. It tests fitted quantities only.

## Comparison

The tables are derived by `../capture_d1b.py` from the saved FullProf artifacts
without running edi or crysta. Displacement amplitudes are converted with the
root-sum-square length of their reduced-lattice basis columns in the PCR's
unstrained `reference_cell`. Magnetic amplitudes use FullProf's printed effective
unit vectors. The orbit weights are the spatial multiplicities in the FullProf
`.out` records. The native ISO amplitude is the signed FullProf amplitude
multiplied by that column norm. The normalization is independent of the trial
cell. Unpolarized diffraction permits one simultaneous reversal of the magnetic
amplitudes. All relative signs and the displacement signs are compared.

The fit compares each signed mode amplitude, both phase scales and all cell
parameters to the corresponding final summary value. The absolute allowance is
one printed standard uncertainty plus half a unit in the last printed digit. The
column conversion also scales the mode allowance. Fixed quantities have only
the printing allowance. Both phases use primitive settings and the fully
occupied neutron model uses the same scale convention as FullProf.

The agreement check uses the all-included least-squares `Rp`, `Rwp`, `Rexp`
and `Chi2` rows, with the printed rounding interval of 0.005 in their displayed
units. The number of degrees of freedom must match exactly. For example, the
two summaries report least-squares `Rwp` of 1.69% and 1.81% and `Chi2` of 3.86
and 4.48, respectively.

Recreate the fixture from the extracted archive and the saved runs using
`python tests/fixtures/symmetry_mode_fitting/capture_d1b.py EXTRACTED_CW ALL_FITS`.
The manifest pins the source-control hashes and the exact captured input and
output bytes.
