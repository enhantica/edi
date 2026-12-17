---
title: "Instrument from a standard: CeO₂ size-strain round robin, laboratory X-ray"
description: >-
  The ceria size-strain round robin measured in Le Mans: the instrument fitted on an annealed CeO₂ standard, its cell
  fixed at an assumed reference value, and exported as an instrument file.
---

# Instrument from a standard: CeO₂ size-strain round robin, laboratory X-ray

The size-strain round robin of the IUCr Commission on Powder Diffraction (D. Balzar et al., J. Appl. Cryst. 37, 911
(2004)) measured two CeO₂ powders on the same instruments: an annealed powder with narrow lines, the instrumental
standard, and a nanocrystalline powder whose lines are broadened by its small crystallites. This case uses the
Le Mans laboratory diffractometer: Cu Kα1 and Kα2 with a graphite monochromator in the diffracted beam.

This is lesson 3.15, the first part, done by an instrument scientist once per instrument configuration: the
standard alone (structure **annealed**, experiment **standard**). A standard's cell is fixed, never fitted: with a
certified standard, at its certificate value. The round robin's annealed ceria has none, so its cell is fixed at an
assumed value, NIST SRM 674b's certified 5.41153 (30) Å for another ceria. With the known wavelengths, the zero shift and
the sample displacement carry the angle calibration. The fit frees them with U, V, W, X, Y, the asymmetry S/L, with
D/L tied to it, and the background, its intensities extracted (Le Bail), and the instrument is exported as
`lemans.irf`. At a synchrotron or a constant-wavelength neutron source,
fit the wavelength against the fixed cell instead. The second part, lesson 3.17, a user's sample with that file, is
[`pd-xray-cwl_ceo2-round-robin_sample`](../pd-xray-cwl_ceo2-round-robin_sample/index.md).
The app lists it as **CeO₂ [Fm-3m] · Standard, instrument broadening, laboratory X-ray**.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_ceo2-round-robin/project --dry
python -m edi instrument save docs/user/cli/pd-xray-cwl_ceo2-round-robin/project standard lemans.irf
```

The `instrument save` command exports the calibration; the native `edi instrument` commands work the same way.

## What is checked

`expected.json` holds the point count and the size of the free set (references), and regression pins of the fit's
iteration count, reduced chi-square and Rwp (`tools/checks/cli_projects.py`).
