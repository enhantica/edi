# Auto fit

Auto fit chooses for you what to fit and in which order. It needs a model that is roughly right: the space group, the
unit cell and the atoms near their places. It does not solve a structure.

- **In the app:** press **Fit** with no **Free** box ticked, then choose **Auto fit**.
- **With the assistant:** ask it to fit your project.
- **In Python:** `project.fit_sequence()`.

Auto fit decides only what the measured data can decide; what needs your knowledge of the material, its physics or
chemistry, it leaves to you and may name as a hint.

A sequential or parametric scan has no Auto fit.

## What it fits, and in which order

| Group | What is fitted |
| --- | --- |
| 1. Profile | unit cell, 2θ zero or time offset, background; then peak widths and asymmetry |
| 2. Structure, with the profile fixed | scale; coordinates; effects you switched on, such as extinction; atomic displacements; magnetic moments |
| 3. Everything together | all of the above |
| 4. Effects you did not switch on | extinction, surface roughness and absorption, one at a time, where they can apply |
| 5. Weak parameters | those the data do not determine are held |

A single crystal starts at group 2. Without a structure the intensities are fitted freely, as in a
[Pawley fit](rietveld-le-bail-and-pawley.md), and the run ends after group 1. Banks and datasets of a joint fit go
through the groups together. When a group fails, Auto fit goes back to the last good result and tries the group in two
parts. If a group was worse only with some terms set to 0, its other terms are tried once more at the end.

At the end the held parameters are asked once more. If some stay held, or the peak shape is not physical, everything is
fitted once more from your own values. That end is kept when it is more than 1 % lower and passes the checks; when it
was lower but did not pass, a message says why. A run makes at most 60 fits. If that is not enough, the best result so
far stays, and the parameters it did not reach are listed.

## What it leaves alone

- The wavelength, the Kα ratio, the polarisation and the linear and quadratic d-to-TOF terms.
- Everything from a loaded instrument file. Only the zero or time offset is fitted. The width of the sample is fitted
  through its [size and strain](crystallite-size-and-strain.md), if you chose such a model.
- Your constraints, and the positions of your background points. A missing background is estimated.
- A background with more than one point for ten data points. A message says so; tick it to fit it.
- Background points without data in the fitted range, in an excluded region for example. A message names them. They keep
  their value, also when you tick them.
- Occupancies, unless you tick them.

A phase with magnetic peaks alone takes its scale from its nuclear phase, the one with the parent space group. When edi
does not know that phase, the scale can stay at your value, and a message says that the moments depend on it.

## When Free boxes are ticked

Ticked boxes are your choice of what to fit, and nothing else is added. In the app, **Fit** is then an ordinary fit of
exactly these parameters. The assistant and Python can still run Auto fit: it fits them all at once, then a second time
from the same start, with the scales first, and keeps the better result. The second fit stops at twice the iterations
of the first, unless it is lower by then. If the two ends differ, the result depends on your start values, and Auto fit
says so: check them. If both fits fail, it fits the same parameters group by group. No effect is tried.

## Held, tried, hint

- **Held:** the data do not determine this parameter. Its value is less than twice its uncertainty, or it cannot be told
  apart from another one (a correlation above 0.99). It is held at 0 where 0 means "no effect", else at its value,
  and only if the fit stays as good. A value that [cannot be true](#a-negative-b-and-other-values-that-cannot-be-true)
  is held in any case. This is not an error; do not read a result from it. For a term held at 0 the report gives the
  fitted value where it knows it.

  The 2θ zero and the time offset are not held for a small value. They say how well the sample is placed, and that is
  never exactly 0. Auto fit holds one only if you keep it fixed, if the data cannot determine it or tell it apart from
  another parameter, if the fit does not end with it, or if it makes one dataset of a joint fit worse. The step says
  which. In a joint fit the offset of each bank that was left out because a fit did not end is tried once more by itself.
  With boxes ticked, an offset is fitted only if its box is ticked. The time shift of a single special reflection is no
  offset of the instrument: it is held when it is small, like other terms.
- **Tried:** Auto fit switched an effect on and fitted everything again. It keeps the effect only when it passes a test:
  - extinction, for a single crystal, must be clearly above zero and improve the fit. A detector that loses counts at the
    strongest reflections looks the same;
  - surface roughness, for X-ray powder data, is tried only when a B is clearly negative, and must cure it. A roughness
    that leaves every B positive is not found: switch it on yourself if you expect one;
  - absorption, for time-of-flight data, must be clearly above zero and at least 0.03 Å⁻¹.

  Otherwise the effect is off again. Auto fit cannot see the shape of your sample: switch the roughness off if it was
  not a flat plate.
- **Hint:** something Auto fit names but does not decide: preferred orientation, sample displacement, transparency,
  occupancies, a missing atom or phase. If you have a reason to expect it, set it up, tick its box and fit again. A
  better fit alone is no reason: preferred orientation often improves a fit when the grains are not oriented at all.

## A negative B and other values that cannot be true

A negative B (or U) has no physical meaning. While Auto fit runs, a B may be negative: a correction that is tried later
can still cure it. A B that is still negative after the last fit is held at 0, and everything else is fitted once more,
even if χ² gets worse. The same goes for a Lorentzian term or a scale below zero. A pseudo-Voigt mixing outside 0 to 1
is held so that it just reaches the limit at that end of the pattern. A Gaussian peak width that would fall below zero
is held just above it where it is smallest: W or σ₀ then follows the other width terms, which stay free. Only if that
does not work, one of them is held at 0. It makes no difference whether you ticked the boxes or not.

Such a limit is not a result. The report says what the value would have been with its uncertainty, for example
−0.69(35), and gives the reduced χ² with and without the limit. A value far below zero is a sign that something is
missing or wrong:

- **All B too low:** absorption, [surface roughness](surface-roughness.md) of a flat X-ray sample, or a background that
  is wrong at high angles or short times.
- **One B too low:** the wrong atom type, or an occupancy that is too low.
- **No clear pattern:** preferred orientation, or a phase that is missing.

Correct that, tick the B and fit again.

Auto fit cannot always get there. Sometimes no fit is possible with a value at its limit, or a peak width or the mixing
stays impossible although terms were held for it. Then the fit from before these holds stays. Anisotropic displacements
that were already impossible in your project are not changed either: correct them, or make the atom isotropic. In each
case a message names the value, and the run is **Not physical**: look for the cause before you use the result. Values
you keep fixed yourself are not judged.

The ordinary **Fit** never holds a value for you: it shows what comes out, in red if it [cannot be
true](which-values-a-fit-can-free.md#after-a-fit-red-values-and-marks).

## The end of a run

While it runs, the chart follows each step that is kept. The fit results then show below their tables what cannot be
true, what was held and what the data do not determine. **Show steps** lists each step with its χ², what was held or
tried, and why. Strong correlations are named. If the fit ends more than
2 % worse than it began, your project comes back unchanged, with the reason. Otherwise the **Free** boxes show what the
last fit varied, so the next **Fit** is an ordinary fit of these. One **Undo** takes back the whole run.

Most runs take seconds or a few minutes. Time-of-flight data with several banks can take much longer: about half an hour
for the four banks of the Ho₂BaCuO₅ example with nothing ticked. **Stop** gives your project back unchanged.

A finished run is not always the right one. From a poor start a fit can stop at a wrong end without a sign. Look at the
difference curve, and if it is bad, correct the cell or the peak widths and fit again.
