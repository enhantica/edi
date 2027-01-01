# Fitted backgrounds saved by edi 26.20 and 26.21

Each folder starts from the `fitted-auto-<type>` input beside it. The released Linux wheel named in the folder opened it,
fitted its free background values (`Project.analysis.fit()`) and saved it in place:

- `fitted-fixed-26.21-<type>`: the values were fixed again before the save. The list of what the fit varied
  (`_fit_result_parameter`) holds value and uncertainty rounded (383.3 5.2), the background table six digits (383.262).
- `fitted-free-26.20-polynomial`: the values stayed free, so each has its uncertainty beside it. 26.20 wrote no list.

Wheel of 26.21: sha256 `851e218f1b3362305c9eb48b8d7ba37a74991d2fd5720fe9b1ae85d1063617a2`. Wheel of 26.20: sha256
`88f41cfa64ca602980c84d38f1462c5963d861c7bd7ddc68bffb31e3562dcc8d`. The files are inputs of
`tests/system/py/test_background_replaced_message.py`, not references for any fitted number.
