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
and `Chi2` rows. The number of degrees of freedom must match exactly. The
original printed factors retain a rounding allowance of 0.005 in their displayed units.
The HT Chi² comparison fixes both FCJ apertures to zero. FullProf's converged
unrestrained symmetric fit prints 3.892 over 349 degrees of freedom in the
conventional all-included row. An EasyDiffraction fit from the archived symmetric
starts must converge with the same degrees of freedom and reach Chi² at or below 3.892.

The forward comparison loads FullProf's final PCR and calculates on the 398
interior channels from 10.2 to 89.6 degrees. FullProf zeroes the first reported
channel and uses the initial background at the last. Each engine sums weighted
squared differences against the same observed counts and divides by 347 degrees
of freedom, keeping all 51 fit directions in the denominator. The FullProf
residual comes from the converged plot's Diff column with the Iwg=0 observed
variance. Half the last decimal place of FullProf's reported Chi² sets the
parity allowance at 0.0005.
The LT fit keeps its original comparison.

With FCJ active, the converged unrestrained FullProf capture reports Chi² 3.855 over
349 degrees of freedom. EasyDiffraction reported 3.854242 over the same denominator.
This comparison is reported here, and the difference in the two FCJ profile conventions
is documented in [the FullProf import ADR](../../../../docs/dev/adrs/0096-fullprof-project-import.md#calculated-differently-the-project-imports-results-differ).

### The magnetic modes of the HT case

The HT observations are from above the ordering temperature. The archive control
restrains each of the six free magnetic modes to 0.01 with a sigma of 0.03, and
its summary prints 0.010(30) for each, which is the restraint. EasyDiffraction
has no restraints, so its modes are compared with the FullProf fit without them.
`HoBaCuO-HT_y0modes-unrestrained.tsv` holds that fit's modes and standard
uncertainties, 0.9 to 2.7 in FullProf's units, and the Chi² of the unrestrained
fit with FCJ. Each mode must agree within FullProf's standard uncertainty alone.

`Rp` and `Rwp` must not be above FullProf's within their printed precision. They
may be lower. The data do not determine the six modes, so a fit may stop anywhere
in the flat bottom they leave. What counts as flat is the 95 % point of chi-squared
with six degrees of freedom, 12.59, times 3.855, the reduced chi-squared of these
data: 48.5 in the sum of weighted squares of about 1345. The fitted sum may be
above FullProf's by no more than that, and the sum with the six modes held at 0
above the fitted one by less than that. In the fit itself `Rwp` is the stricter
limit. The limit of the sum, 1394.1, must still refuse moments these data exclude:
with all six modes held at 1 the sum is 1596. Displacements, cells and scales are
compared as in the LT case, and the fixed modes stay 0.

The modes come from a run on 2027-01-02 of the symmetric control described below,
with the same executable. It converged at cycle 414 with the same factors as the
first run at cycle 410. The final control of that first run,
`Sequential-Modes/HoBaCuO-HT_y0modes-symmetric-final.pcr`, is a second witness: its
modes are the same within 1.5 %. The complete .out SHA-256 of the later run is
`45757a32fd02f6749e1e88b8d27884215620d340cc8f321b3e3bd066e01f50e9`.
The unrestrained control with FCJ, run again on that day, printed the same Chi²
3.855. Its modes agree within a hundredth of these uncertainties and its
uncertainties within an eighth, but it used all 3000 cycles without converging, so
it is not the reference.

### Reproduce the symmetric HT comparison

Use the generated `Sequential-Modes/HoBaCuO-HT_y0modes-symmetric.pcr` with the original
observations and external reflection list. The generator keeps Npr=7 and the original
model and fit codes. It sets S_L and D_L to zero for both phases, clears NLI and removes
the six accompanying restraint records. The control allows 5000 cycles, retains the
original Eps of 0.02 and uses four relaxation factors of 0.01.

Run from a disposable copy using the FullProf command above with the symmetric
control's basename. FullProf printed convergence at cycle 410 and wrote the final
agreement factors before the final-output error. The frozen excerpt records both
zero-aperture rows, convergence, degrees of freedom and the conventional all-included
factor at three decimal places. The lower precision headline prints 3.89.

Save the final PCR and the `_01.plt` from that same run. The generator replaces
only the overflowed cycle count `***` with `20` in the final PCR so a reader can
parse it. The cycle count does not enter the forward calculation. It preserves
the plotted bank through the last observation and drops the subsequent reflection
list. The raw final PCR SHA-256 is
`f54f78cc9603bf431eb75fd7072350482d70cca435982751876f885aaa62e684`.
The raw plot SHA-256 is
`f2a53c8f38c6b586412bd8694cffb461e643dbf3a9b0be16b4804e3b5742b93c`.

The FullProf 8.50 executable SHA-256 is
`ef0905f7b4a5b1f8d4ab3ee3eb0d79addb880db2fe7ee25a057fb67a35fcb9d6`.
The symmetric input SHA-256 is
`d49687cac2ef05930e8684a8349bce06dac8f14747c79f8273841b6af4b94a92`.
The complete symmetric .out SHA-256 is
`1c7e4068f89a05010f81e00baba92f6c2680ae6dedcb67017b2fd5de8c11b67b`.

The retained FCJ-on output excerpt came from an independent unrestrained run with
3000 available cycles, original Eps of 0.02 and four relaxation factors of 0.02.
It converged at cycle 291. Its input SHA-256 is
`f8647688814e09ed11fbc89cf9bf18e469558257e52d6f2d4e19c6275bf4e70c`.
Its complete .out SHA-256 is
`4dea4cc09cde0a79f682ab13fc347a8aee05d74360f307313ba91e7950bbc058`.

Recreate the fixture from the extracted archive and the saved runs. The manifest
pins the original controls, shared input data and frozen outputs.

```bash
python tests/fixtures/symmetry_mode_fitting/capture_d1b.py EXTRACTED_CW ALL_FITS \
  --ht-unrestrained-output FCJ_ON.out --ht-symmetric-output FCJ_OFF.out \
  --ht-symmetric-endpoint FCJ_OFF_FINAL.pcr --ht-symmetric-plot FCJ_OFF_01.plt \
  --ht-modes-output FCJ_OFF_MODES.out
```
