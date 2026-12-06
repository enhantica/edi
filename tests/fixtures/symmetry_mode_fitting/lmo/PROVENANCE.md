# LaMnO₃ in FullProf

The input is `LMO_Modes_Pnma.pcr` and `lamn_3t2.dat` from the FullProf Suite
Examples. The frozen fixed deck in crysta's
`tests/fixtures/symmetry_mode_fitting/lmo/` supplies the published amplitudes and
the observation file. Its manifest records the original PCR and frozen input
hashes. The two edi decks retain the original fixed calculation and the
existing shifted-start fit, whose seven amplitudes start at 80% of the fixed
values and are the only fitted parameters.

Both decks received these changes.

- Set `Npr` from 7 to 5 in the pattern and phase for symmetric pseudo-Voigt.
  Turn off the asymmetry by setting `Asy1` from 0.09393 and `Asy2` from 0.03215
  to zero.
- Set `Iwg` from 1 to 0 for ordinary chi-squared weighting.

The visible generator `../capture_lmo.py` ran **FullProf.2k 8.50 (Jun2026-ILL
JRC)** using `~/Applications/fullprof/fp2k` with `FULLPROF` set to its containing
directory. Each invocation received `LMO_Modes_Pnma`, `lamn_3t2`, and an empty
line on standard input. The manifest pins the executable, the two PCRs, the
observations, the fixed calculation's `LMO_Modes_Pnma.prf`, and the shifted
fit's `fit.sum`. Trailing spaces are removed from the summary lines.

From the edi root, set `CRYSTA_SOURCE` to the checkout supplying the frozen
input and choose a new output directory.

```sh
FULLPROF="$HOME/Applications/fullprof" python \
  tests/fixtures/symmetry_mode_fitting/capture_lmo.py \
  --fixed-capture "$CRYSTA_SOURCE/tests/fixtures/symmetry_mode_fitting/lmo" \
  --output "$HOME/runs/lmo-symmetric-pv" --fp2k "$HOME/Applications/fullprof/fp2k"
```
