# LaMnO₃ in FullProf

The input is `LMO_Modes_Pnma.pcr` and `lamn_3t2.dat` from the FullProf Suite
Examples. The frozen fixed deck in crysta's
`tests/fixtures/symmetry_mode_fitting/lmo/` supplies the published amplitudes and
the observation file. Its manifest records the original PCR and frozen input
hashes. The two edi decks retain the original fixed calculation and the
shifted-start fit, whose seven amplitudes start at 70% of the fixed values and
are the only fitted parameters. With conventional weights, the 80% start for
Q3 falls inside its FullProf standard uncertainty. The 70% starts put every
amplitude outside its own uncertainty.

Both decks received these changes.

- Set `Npr` from 7 to 5 in the pattern and phase for symmetric pseudo-Voigt.
  Turn off the asymmetry by setting `Asy1` from 0.09393 and `Asy2` from 0.03215
  to zero.
- Set `Iwg` from 1 to 0 for conventional observed-variance weights. In the
  single-pattern numeric job row, `Dum` occupies the eighth field and `Iwg` the
  ninth. The recapture preserves `Dum=1`.

The visible generator `../capture_lmo.py` ran **FullProf.2k 8.50 (Jun2026-ILL
JRC)** using `$FULLPROF/fp2k` with `FULLPROF` set to the suite directory. Each invocation received `LMO_Modes_Pnma`, `lamn_3t2`, and an empty
line on standard input. The manifest pins the executable, the two PCRs, the
observations, the fixed calculation's `LMO_Modes_Pnma.prf`, and the shifted
fit's `fit.sum`. The two `*.weighting.txt` files preserve the weighting line from
each native output. The generator requires FullProf to report conventional
observed-variance weights before it writes the manifest. Trailing spaces are
removed from the summary lines.

From the edi root, set `CRYSTA_SOURCE` to the checkout supplying the frozen
input, set `FULLPROF` to the suite directory, and set `CAPTURE_DIR` to a new
output directory.

```sh
python \
  tests/fixtures/symmetry_mode_fitting/capture_lmo.py \
  --fixed-capture "$CRYSTA_SOURCE/tests/fixtures/symmetry_mode_fitting/lmo" \
  --output "$CAPTURE_DIR" --fp2k "$FULLPROF/fp2k"
```
