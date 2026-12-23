# Surface roughness

A powder pressed flat has a rough surface. In a Bragg-Brentano diffractometer the beam meets that surface at a small
angle for low-angle peaks, and part of the intensity is lost there. A fit without a correction makes up for it with
displacement parameters (B iso) that are too small, or even negative. The effect is strongest for samples that absorb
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
that: do not use it for a capillary or for transmission data. The group gives the reason instead of the choice for
time-of-flight, single-crystal and total-scattering data, and beside a cylinder absorption.

The models were made for X-rays. You can choose one for neutron data too; a and b then only describe how the intensity
falls at low angles.

## Read the result with care

- Roughness and B iso change the intensities in a similar way. Fit them together only when the pattern reaches low
  angles, and look at their correlation and uncertainties.
- Read a and b together. With **Pitschke**, a near 0 within its uncertainty means no measurable loss, and b then
  describes nothing, however small its uncertainty. With **Suortti**, it is b near 0, or a near 1, that means no loss;
  a near 0 is an ordinary result, and b is still measured there.
- A good fit does not prove that the loss is roughness. Another effect with the same trend gives the same numbers.
- A value outside a model's usual range is kept, and a message names it when the fit ends and when the project opens.
- Pitschke's loss is largest at s = 2b and shrinks again below that angle. A message says so when the pattern has peaks
  there.

## An example

[The CeO₂ round robin sample](../cli/pd-xray-cwl_ceo2-round-robin_sample/index.md) frees a, b and B iso. Without a
roughness its B iso goes negative; with the Pitschke model it is positive and reduced χ² falls from 3.02 to 2.54.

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
