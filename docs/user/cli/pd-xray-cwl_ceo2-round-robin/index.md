---
title: "Instrument and sample: CeO₂ size-strain round robin, laboratory X-ray"
description: >-
  Two CeO₂ patterns of the size-strain round robin from one diffractometer: the instrument from an annealed standard by
  Le Bail, and the crystallite size, displacements and surface roughness of a nanocrystalline sample by Rietveld.
---

# Instrument and sample: CeO₂ size-strain round robin, laboratory X-ray

The size-strain round robin of the IUCr Commission on Powder Diffraction (D. Balzar et al., J. Appl. Cryst. 37, 911
(2004)) measured two CeO₂ powders on the same instruments: an annealed powder with narrow lines, the instrumental
standard, and a nanocrystalline powder whose lines are broadened by its small crystallites. This project holds both
patterns of the Le Mans laboratory diffractometer: Cu Kα1 and Kα2 with a graphite monochromator in the diffracted beam.

The app lists it as **CeO₂ [Fm-3m] · Standard and sample, laboratory X-ray**.

| Experiment | Structure | Method | What the fit gives |
| --- | --- | --- | --- |
| **standard** | **annealed** | Le Bail | the instrument: widths, asymmetry and angle calibration |
| **sample** | **broadened** | Rietveld | the sample: crystallite size, displacements and surface roughness |

The fitting mode is **Independent**: one press of Fit fits each experiment on its own. Both patterns open a little off the
data, their peaks slightly shifted and too narrow, and Fit brings them to it.

## The standard gives the instrument

A standard's cell is fixed, never fitted: with a certified standard, at its certificate value. The round robin's annealed
ceria has none, so its cell is fixed at an assumed value, NIST SRM 674b's certified 5.41153 (30) Å for another ceria.
With the known wavelengths, the zero shift and the sample displacement carry the angle calibration. The fit frees them
with U, V, W, X, Y, the asymmetry S/L, with D/L tied to it, and the background: **14 parameters**. The intensities are
extracted (Le Bail). At a synchrotron or a constant-wavelength neutron source, fit the wavelength against the fixed
cell instead.

An instrument scientist does this once per instrument configuration and exports the result as an instrument file,
`lemans.irf`, as lesson 3.15 shows.

## The sample uses it

The sample has that file loaded, and a fit leaves the instrument as the file gives it. Size L and Size G are free with
the scale, the zero, the cell, the background, the B<sub>iso</sub> of Ce and O and the two coefficients of the surface roughness:
**15 parameters**. Lesson 3.17 does this from an empty project.

The file in the project comes from an earlier fit of the standard. To use your own, fit the standard, save its instrument
file and load it into **sample**.

The file describes this diffractometer well. Held at its values, the standard ends at a reduced χ² of 4.76, against
4.65 with the instrument free, and ten single lines from 28.5° to 128.4° are as wide as the file makes them
within 6 %. The sample's size comes out as 227 Å; the round robin's paper gives 224 (1) Å for the same measurement and
model.

The sample is a flat plate in reflection, and its low-angle lines are weaker than the model gives without a roughness.
Fitted without one, B<sub>iso</sub> takes up that loss and goes negative, −0.24 Å² for Ce and −0.31 Å² for O, at a reduced χ² of
3.02. With the Pitschke model both are positive, 0.19 Å² and 0.26 Å², at 2.54. Read them with care: B<sub>iso</sub> and the
roughness act on the same angular trend, and the values depend on the fitted range. Fitted from 38°, without
the two lowest reflections, B<sub>iso</sub> of Ce is −0.03(4) Å². [Surface roughness](../../guides/surface-roughness.md) explains the models.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_ceo2-round-robin/project --dry
python -m edi instrument save docs/user/cli/pd-xray-cwl_ceo2-round-robin/project standard lemans.irf
```

The first command fits both experiments. The second exports the standard's instrument; the native `edi instrument`
commands work the same way.

The reduced χ² of the whole run is 3.60. Each residual is divided by its uncertainty and squared.
The sum over both patterns is divided by 26,002 observations minus 29 free parameters. Each fit has its own:

| Experiment | Reduced χ² at the start | after the fit | R<sub>wp</sub> after the fit |
| --- | --- | --- | --- |
| standard | 149 | 4.65 | 9.23 % |
| sample | 84 | 2.54 | 6.73 % |

## What is checked

`expected.json` holds the point count and the size of the free set (references), and regression pins of the whole run,
of each experiment's χ² and R<sub>wp</sub>, and of the sample's two size terms, two B<sub>iso</sub> and two roughness coefficients
(`tools/checks/cli_projects.py`). The size they give is compared with the round robin's in `PROVENANCE.md`.
