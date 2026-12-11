# Sample broadening references

`generate_gsas.py` runs GSAS-II in `tools/deps/gsas-ii` with zero fit cycles. It
records the pinned commit, lock digest, input digests, grid and calculated
intensity digests, and both GPX file digests. The import copy uses equivalent array serialization
and places the same `ycalc` signal in the observed channel with unit weights.
The sidecar profiles are the independent `ycalc` values. For CW the calculation
extends 8° at each end and writes the full original 18–115° observation range at
0.05° intervals. The padding keeps the tails of reflections centered outside the
observations. For TOF, GSAS-II supplies the reflection intensities, width laws and
windows. The value kernel evaluates the published TCH pseudo-Voigt convolved
with back-to-back exponentials. Its Lorentzian rising argument is
`alpha * delta + i * alpha * H / 2`, as defined in the FullProf TOF notes.
The pinned GSAS-II `EPSVOIGT` routine uses a negative real part for that term.
[Published TOF definition, panels 1–5](https://fpsuite-doc.readthedocs.io/en/latest/_downloads/9e18bc6050f851b6a6e0bfd4e8fd7b39/TOF_FullProf.pdf)

`generate_fullprof.py` runs `fp2k` on three examples from the FullProf testing
archive and on constructed PbSO4 cases using the repository's existing measured
companion. It sets the fitted parameter count and automatic code assignment to
zero. The manifest records the executable and its reported version, exact input
and profile digests, and stdin. The profiles are `Ycal`.

The named LaMnO₃, Hg-1223 and Pr/Ba cobaltite examples are recorded with their
original model parameters. The constructed cases change only the sample model
of the PbSO₄ control and use its recorded angular window.

The positive LaMnO₃ TOF control disables extinction and its code because TOF
extinction is outside native import support. FullProf uses the original Polaris
observations. The import gate removes the two uniform row flags, retaining every
TOF, intensity and sigma token, and checks the calculation range against FullProf.

### TOF parity and stock regression pins

The portable GPXs use a relative save name and a relative phase directory.
The TOF imports retain the observed channel and instrument grid from unmodified
GSAS-II. The manifest hashes the portable GPXs as shipped.
The 1% relative L2 test uses `gsas/corrected-tof`, the zero-cycle calculation
from that same GSAS-II revision with the rising Lorentzian real argument
changed from `-ALP*DT` to `ALP*DT` in `EPSVOIGT`. The control retains the stock
reflection lists, width calculations, profile windows, and exponential-integral
routine. The manifest records the one-line source change, both source hashes,
compiler, locked environment, and each corrected profile's hashes.

Regenerate the control in the pinned GSAS-II environment using a local source
checkout containing the pinned revision.

```bash
pixi run --locked -m tools/deps/gsas-ii/pixi.toml python \
  tests/fixtures/sample_broadening/generate_corrected_gsas.py \
  <scratch-output> --gsas-source <gsas-ii-checkout>
```

The generator first requires the stock calculation to reproduce all ten
checked-in `gsas/stock-tof` profile hashes. The import tests keep the measured
edi-to-stock relative L2 for each case as a labelled regression pin in
`gsas/gsas-reference.json`. The adjacent published-convolution TSVs remain a
separate diagnostic. The padded CW controls keep their original GSAS-II profiles.

### FullProf beam and model matrix

The constructed CW and TOF controls cover Spherical harmonics selectors
15–22, Platelet, Needle, the quadratic Ellipsoid and Stephens strain. A
triclinic quadratic case has a nonzero SZ4 cross term on each beam. The
monoclinic Size-Model 15 case isolates Y22+ beside Y00 to exercise the frame
defined by the FullProf model. The isolated TOF controls calculate over
2700–19100 µs, leaving padding around the same 3000–18700 µs comparison
window as the original combined LaMnO₃ control. Both the unmodified combined
control and the new sources and outputs are pinned to fp2k 8.50, as reported
in `fullprof/fullprof-reference.json`. [FullProf manual and TOF notes](https://fullprof.gitlab-pages.ill.fr/fullprof/documentation.html)
