# MAUD instrument asymmetry examples

Run `python tests/fixtures/maud_asymmetry/extract_examples.py <MAUD> <output>`
with the source revision in `sources.json` to recreate these compact files.
The extracts retain Caglioti, mixing and asymmetry fields, declared angular
limits and the first wavelength. A single emission line and zero displacement
isolate the line shape from source geometry, multi-line weighting and sample
scattering. The shared example represents sio250, bbm48bis, alzrc, Steel16CrNi4,
Ni3Al_faults and the GenericFilteredDiffractometer in the instrument database.
They share the same asymmetry polynomial.

The reference follows MAUD's `InstrumentBroadeningPVCaglioti` CW width and
mixing and its `computeAsymmetry` points and stopping rule. Each symmetric line
is a unit-area pseudo-Voigt at its own file width and mixing. The low-angle
score is the RMS of relative L2 norms after independently normalizing each
line on its grid, without shifting centres. The off controls use a 0.1% bound
to detect any conversion where the reference is symmetric.

The active bounds cover the mismatch inherent to FCJ and the margin for
choosing the fitted pair across a finite set of angles. In the independent
calibration, the symmetric kernel was integrated against the FCJ geometric
weight in the axial displacement coordinate, then a single nonnegative
S/L and D/L pair was fitted to the nine line shapes. The replay compares
using edi's actual imported values and ordinary pattern calculation.

| Example | Symmetric-only low-angle RMS | Direct FCJ low-angle RMS | Gate limit | Direct FCJ high-angle RMS |
| --- | ---: | ---: | ---: | ---: |
| Shared | 65.07% | 15.66% | 19% | 28.96% |
| cpd1h | 70.03% | 22.41% | 27% | 40.60% |
| y2o3 | 33.75% | 3.34% | 6.0% | 10.41% |
| film1 | 121.97% | 57.93% | 65% | 86.44% |
| default | 170.71% | 54.69% | 62% | 98.79% |

For y2o3, U13 of the E04-T77 packet specifies a 0.02° default for an
instrument without a measurement array. The original MAUD y2o3 pattern
also uses 0.02°. The six low-angle and three high-angle validation
centres stay fixed. The y2o3 row uses the independent FCJ quadrature
with one aperture pair fitted to the below-90° members of the ten U13
midpoint lines over the declared 15–150° range. The 6.0% limit allows
2.66 percentage points above its 3.34% validation RMS, comparable to
the previous 2.76-point margin on the 0.004° reference. The other
examples retain their previous 0.004° witnesses.

Above 90° FCJ reverses the side of its tail, while MAUD keeps the low-angle
tail for every positive truncation example. The replay reports that
difference. The film1 Caglioti law is negative from 80.74° to 139.66°,
where MAUD falls back to a half-width of 4e-14°. Its sampled lines use
23–78° and 145–167° so the widths are resolvable on the 0.004° grid.
Sources and calibration run are recorded in the hub's acceptance evidence.
