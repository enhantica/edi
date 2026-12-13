---
title: "Symmetry modes: Ho2BaCuO5, WISH, four banks"
description: >-
  FullProf's Ho2BaCuO5 example on WISH, opened from FullProf's own files: four time-of-flight banks, the nuclear
  structure and the magnetic order described by symmetry-mode amplitudes, fitted from FullProf's minimum.
---

# Symmetry modes: Ho2BaCuO5, WISH, four banks

Ho<sub>2</sub>BaCuO<sub>5</sub> measured at 1.5 K on WISH (ISIS), four time-of-flight banks. The nuclear structure is
described by the displacive symmetry modes of its parent and the magnetic order by the magnetic modes of the group
P112<sub>1</sub>'/a, so the fit refines mode amplitudes instead of coordinates and moments. A small Ho<sub>2</sub>O<sub>3</sub>
impurity is the second phase.

The project is FullProf's own example, opened from its `.pcr` with the banks and instrument files beside it
(`fullprof/`). It keeps FullProf's free set: per bank the scale, extinction, special reflections, peak shape and
background, and the mode amplitudes the `.pcr` refines. The scales start 15 % below FullProf's minimum, the free
background points 10 % below, the Gaussian widths 40 % above and the Ho₂O₃ cell 0.3 % short, so that Fit visibly
changes the pattern. The fit returns to the same minimum.

The app lists it as **Ho₂BaCuO₅ [P2₁'/c] / Ho₂O₃ [Ia-3] · WISH @ ISIS**.

## Run it

```bash
python -m edi fit docs/user/cli/pd-neut-tof_ho2bacuo5-wish/project --dry
```

`--dry` leaves the project unchanged; drop it to write the fitted values back. To open FullProf's files directly, fit them into a new folder:

```bash
python -m edi fit docs/user/cli/pd-neut-tof_ho2bacuo5-wish/fullprof/Ho2BaCuO5_1p5K_modes.pcr --output ho2bacuo5-fitted
```

`python -m edi` takes `--dry` only for a saved project; the standalone `edi fit` also runs a `.pcr` dry.

## What is checked

`expected.json` compares the fitted magnetic mode amplitudes with FullProf's refinement (`kind: reference`, each within
FullProf's own uncertainty) and pins edi's convergence facts (`kind: regression-pin`). CI runs this project through
`python -m edi` on every pull request (`tools/checks/cli_projects.py`). The source of every value is in `PROVENANCE.md`.
