---
title: "Instrument from a standard: CeO₂ size-strain round robin, laboratory X-ray"
description: >-
  The ceria size-strain round robin measured in Le Mans: the instrument fitted on an annealed CeO₂ standard, saved as
  an instrument file and loaded, locked, for a nanocrystalline CeO₂ whose size terms alone are fitted.
---

# Instrument from a standard: CeO₂ size-strain round robin, laboratory X-ray

The size-strain round robin of the IUCr Commission on Powder Diffraction (D. Balzar et al., J. Appl. Cryst. 37, 911
(2004)) measured two CeO₂ powders on the same instruments: an annealed powder with narrow lines, the instrumental
standard, and a nanocrystalline powder whose lines are broadened by its small crystallites. This case uses the
Le Mans laboratory diffractometer: Cu Kα1 and Kα2 with a graphite monochromator in the diffracted beam.

The project holds both: the experiment **standard** (structure **annealed**) and the experiment **sample** (structure
**broadened**). Each powder has its own structure, so a joint fit of the two shares no parameter. The tutorial fits
the standard's instrument widths, exports them as `lemans.irf`, loads that file into a fresh sample experiment before its first observations,
and fits only the sample's size terms. The size they give is compared with the round robin's in `PROVENANCE.md`.
The app lists it as **CeO₂ [Fm-3m] · Laboratory X-ray**.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_ceo2-round-robin/project --dry
```

The project as saved fits the standard's calibration (the sample's parameters are fixed). The end of the tutorial,
the sample with the instrument file, is the fixture
[`pd-xray-cwl_ceo2-round-robin_sample`](../pd-xray-cwl_ceo2-round-robin_sample/README.md).

To set up an instrument from a file, use `python -m edi instrument load PROJECT EXPERIMENT FILE [--bank N]`
while the new experiment holds a calculation grid. Load its first observations after the instrument.
Use `instrument save` to export the calibration, and `instrument lock` or `instrument unlock` to control
refinement of an experiment's current instrument. The native `edi instrument` commands work the same way.

## What is checked

`expected.json` holds the point count and the size of the free set (references), and regression pins of the fit's
iteration count, reduced chi-square and Rwp (`tools/checks/cli_projects.py`).
