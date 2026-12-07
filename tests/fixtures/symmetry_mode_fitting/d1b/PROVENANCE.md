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
and `Chi2` rows. The number of degrees of freedom must match exactly. Each
printed factor has a rounding allowance of 0.005 in its displayed units.
The HT `Chi2` allowance also includes the change in diffraction residual when
FullProf fits without its six linear restraints.

The restrained `.out` reports a diffraction residual of 1347 over 349 degrees
of freedom and a restraint penalty `LR` of 0.00166. With the same observations,
reflection list and starting values, FullProf reports 1346 over 349 without
the restraints. The penalty is evaluated at the restrained solution. The paired
residuals measure the effect of removing the penalty and fitting again. Both
residuals are printed to the nearest integer, so the extra allowance covers
`(1347 - 1346 + 0.5 + 0.5) / 349`. The HT comparison remains centered at the
printed 3.86 with a total allowance of 0.010730659. The LT comparison remains
centered at 4.48 with an allowance of 0.005.

### Reproduce the HT allowance

Make two copies of the corrected HT control in separate run directories. Retain
the referenced observation and reflection files. On both copies, set `NCY`
to 500, `Eps` to 0.001 and the four relaxation factors to 0.10. On one copy,
set `NLI` to zero and remove the six linear-restraint records and their
coefficients before the plot range. Run both copies with the same command
above. The default steps diverged when the restraints were removed. The
relaxed restrained fit reproduced the original residual and penalty, and the
unrestrained run printed the same integer residual at both 100 and 500 cycles.
The 500-cycle unrestrained run reached the cycle limit and printed its final
values before the final-output error. The allowance uses that reported
difference at the precision of the diffraction residuals.

The capture used the FullProf 8.50 executable with SHA-256
`ef0905f7b4a5b1f8d4ab3ee3eb0d79addb880db2fe7ee25a057fb67a35fcb9d6`.
The unrestrained input SHA-256 is
`e4b7eb80b34fceb52d47ae856793191cbe9f9d11f522a7391d7ebf6e3d91c372`,
and its full output SHA-256 is
`64c6645e082064388b9557ac4defccb310a0c8d846885277d897cf477b314b16`.
The fixture stores the all-included output excerpt. Pass the full unrestrained
output to the generator with `--ht-unrestrained-output` to regenerate the excerpt.

Recreate the fixture from the extracted archive and the saved runs using
`python tests/fixtures/symmetry_mode_fitting/capture_d1b.py EXTRACTED_CW ALL_FITS`.
The manifest pins the source-control hashes and the exact captured input and
output bytes.
