# Surface roughness

A powder pressed flat has a rough surface. In a Bragg-Brentano diffractometer the beam meets that surface at a small
angle for low-angle peaks, and part of the intensity is lost there. A fit without a correction makes up for it with
displacement parameters (B<sub>iso</sub>) that are too small, or even negative. The effect is strongest for samples that absorb
strongly.

## Choose a model

Open the Experiment page, the **Extra** tab and the **Surface roughness** group:

| Model | Factor on the intensity, with s = sin θ | No correction at |
| --- | --- | --- |
| None | 1 | |
| Suortti | [a + (1 − a) exp(−b/s)] / [a + (1 − a) exp(−b)] | b = 0, or a = 1 |
| Pitschke | [1 − (a/s)(1 − b/s)] / [1 − a(1 − b)] | a = 0 |

Both start at a = 0 and b = 0, which changes nothing. Free a and b to fit them.

Choosing a model states that your sample is flat and was measured in symmetric reflection. The program cannot check
that: do not use it for a capillary or for transmission data. [Auto fit](auto-fit.md) tries a roughness by itself when a
B<sub>iso</sub> is clearly negative; switch it off again if your sample was not flat.

The correction is for constant-wavelength X-ray powder data, which the models were made for. For neutron, time-of-flight,
single-crystal and total-scattering data the group is not shown, nor beside a cylinder absorption: set
**Absorption** to None first. In Python and in a project file such a choice is refused with the reason.

## Free it last

Fit the scale, cell, background, widths and structure first, with a and b fixed at 0. Then free a and b and fit again.
Far from the fit, a and b are pulled to values that have nothing to do with the surface, and the fit can stop there.

In a scan the first pattern can be far from its fit, so take care there:

- **Parametric fit:** fit all the patterns with a and b fixed at 0, then free them and fit again. Each pattern starts
  from its own last result.
- **Independent and sequential scans:** these cannot free a parameter halfway, as the results already written lack it.
  With **Pitschke**, free a and b from the start. With **Suortti**, keep a at 0 and free b only: with both free, the fit
  can end near a = 1 and b = 0, where neither changes the pattern.

Use a and b only from a fit that ended successfully. If it says that it did not converge or is not physical, or ends at
a higher reduced χ² than the fit without roughness, do not use them: start again as above, or from the second start below.

### The second start for Pitschke

With **Pitschke**, a fit from 0 can end with a near 0 and b far outside its range of 0 to 0.3. A message then names b.
This happens when the pattern has peaks at such low angles that the loss turns round there: at a = 0, b has no effect
yet, and the first step can move a the wrong way. Starting from 0 again would end the same way. Set a to 0 and b to 0.3,
the upper end of its range, and fit again.

If both fits ended successfully with a and b in their ranges, keep the one with the lower reduced χ². A low χ² from a
fit that did not converge, or with values outside the ranges, says nothing.

## Read the result with care

- Roughness and B<sub>iso</sub> change the intensities in a similar way. Fit them together only when the pattern reaches low
  angles, and look at their correlation and uncertainties.
- For a weak loss, fit without roughness. The authors of the Pitschke model found 0.092(9) for b on a rough sample and
  0.019(160) on a smooth one: a value whose uncertainty is larger than itself.
- With **Pitschke**, b is the depth of the rough layer over two thirds of the mean particle size. The authors expect less
  than 0.3 for real powders and found 0.003 to 0.110. A larger b still describes the measured intensities, but not a
  rough layer.
- Read a and b together. With **Pitschke**, a near 0 within its uncertainty means no measurable loss, and b then
  describes nothing, however small its uncertainty. With **Suortti**, it is b near 0, or a near 1, that means no loss;
  a near 0 is an ordinary result, and b is still measured there.
- A good fit does not prove that the loss is roughness. Another effect with the same trend gives the same numbers.
- A value outside a model's usual range is kept, and a message names it when the fit ends and when the project opens.
- A fit that ends with a negative factor at a peak is **Not physical**: it did not succeed, however low its reduced χ².
  The values are kept and the peak is drawn downwards, but a and b do not describe a surface. Do not use the other
  values of that fit either: the scale, B<sub>iso</sub> and the intensities of a Pawley fit were fitted together with a and b, and
  an intensity beside such a peak can be far off. Set a and b back to 0 and fit as above, or fix one of them at another
  value.
- While the factor is negative at a peak, the pattern cannot be saved as CSV, nor the structure of such a fit as
  CIF. Correct a and b, fit again and save.
- Pitschke's loss is largest at s = 2b and shrinks again below that angle. A message says so when the pattern has peaks
  there. Below s = b the authors call the formula empirical: a and b have no geometrical meaning for such peaks.

## An example

[The CeO₂ round robin](../cli/pd-xray-cwl_ceo2-round-robin/index.md) frees a, b and B<sub>iso</sub> of its experiment **sample**. Without a
roughness its B<sub>iso</sub> goes negative; with the Pitschke model it is positive and reduced χ² falls from 3.02 to 2.54. That
holds for the full pattern, from 20°: fitted from 38°, without the two lowest peaks, B<sub>iso</sub> of Ce is −0.03(4) Å², which is not
different from 0.

## Sources

- P. Suortti, *J. Appl. Cryst.* **5** (1972) 325–331, [doi:10.1107/S0021889872009707](https://doi.org/10.1107/S0021889872009707).
- W. Pitschke, H. Hermann and N. Mattern, *Powder Diffr.* **8** (1993) 74–83,
  [doi:10.1017/S0885715600017875](https://doi.org/10.1017/S0885715600017875).
- W. Pitschke, N. Mattern and H. Hermann, *Powder Diffr.* **8** (1993) 223–228,
  [doi:10.1017/S0885715600019412](https://doi.org/10.1017/S0885715600019412).

Both formulas are written here so that the factor is 1 at 2θ = 180°, and the constant part of the papers' loss goes into
the scale.

## In Python and in the project file

```python
experiment.surface_roughness_type = 'suortti'
experiment.surface_roughness.suortti_a.free = True
experiment.surface_roughness.suortti_b.free = True
```

```text
_surface_roughness.type       suortti
_surface_roughness.suortti_a  0.5()
_surface_roughness.suortti_b  0.1()
```

Empty brackets mark a parameter as free. Both command lines read these items, fit them and save them.
