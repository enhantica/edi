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
the standard's instrument widths, exports them as `lemans.irf`, loads that file into the sample, where it is locked,
and fits only the sample's size terms. The size they give is compared with the round robin's in `PROVENANCE.md`.
A project edi saved needs no file: the tutorial also loads the standard's experiment into a new project, swaps in the
sample's pattern, locks the instrument and fits the same size terms (lesson 3.13, step 8).

The app lists it as **CeO₂ [Fm-3m] · Laboratory X-ray**.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_ceo2-round-robin/project --dry
```

The project as saved fits the standard's calibration (the sample's parameters are fixed). The end of the tutorial,
the sample with the instrument file, is the fixture
[`pd-xray-cwl_ceo2-round-robin_sample`](../pd-xray-cwl_ceo2-round-robin_sample/README.md).

The same without a file, from the fitted project's standard (the native route):

```bash
python -c "import easydiffraction as edi; a = edi.Project.load('ceo2'); b = edi.Project(name='ceo2_native'); b.structures.add_from_edi_path('ceo2/structures/annealed.edi'); b.experiments.add_from_edi_path('ceo2/experiments/standard.edi'); e = b.experiments['standard']; e.data = a.experiments['sample'].data; e.peak.broad_lorentz_size = 0.1; e.peak.broad_gauss_size = 0.03; e.peak.broad_lorentz_size.free = True; e.peak.broad_gauss_size.free = True; b.save_as('ceo2_native')"
python -m edi instrument lock ceo2_native standard
python -m edi fit ceo2_native
python -m edi instrument unlock ceo2_native standard
```

`python -m edi instrument` also loads an instrument file into an experiment (`load PROJECT EXPERIMENT FILE [--bank N]`)
and writes one (`save PROJECT EXPERIMENT FILE`), as the native `edi instrument` command does.

## What is checked

`expected.json` holds the point count and the size of the free set (references), and regression pins of the fit's
iteration count, reduced chi-square and Rwp (`tools/checks/cli_projects.py`).
