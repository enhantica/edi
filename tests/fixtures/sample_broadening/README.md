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

### Stock and published TOF curves

The TOF import uses the portable GPX and the unmodified GSAS-II profile in
`gsas/stock-tof`. Both files were recovered from edi `23ccbada5`, which ran
the pinned GSAS-II at zero cycles. The adapter faces a 1% relative L2
requirement on that full grid, as it does for the unchanged padded CW cases.

The neighbouring TOF TSV files still record the separately evaluated published
convolution. The generator runs the stock and published calculations with the
same control parameters, checks that their grids coincide, and records each
profile's digest. The portable TOF GPX receives the stock observations. The
published reference remains a convention diagnostic and does not stand in for
the stock import target.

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
