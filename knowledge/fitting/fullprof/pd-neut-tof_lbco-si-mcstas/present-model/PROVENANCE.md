# FullProf on the present model of `pd-neut-tof_lbco-si-mcstas`

FullProf.2k 8.40 (Feb2026) fitted the model the example has now, with B iso of La and Ba held at 0.2 and of Si at 0.89
(25 free parameters). One run from the project's start on 2027-01-01, `printf 'fit\n\n' | fp2k`; it converged at cycle
44. No test runs FullProf. These values are not in `expected.json`.

| | FullProf | edi |
| --- | --- | --- |
| Rwp | 4.58 % | 4.576 % |
| Co, B iso | 0.300(87) | 0.297(87) |
| O, B iso | 2.168(28) | 2.168(29) |
| LBCO, cell a | 3.89029(13) | 3.89029(13) |

edi's values are those of its own fit of the same model.

## The displacements the simulation used

They are not known for this data set. The notebooks of the DMSC summer school
(`ess-dmsc-dram/dmsc-school-notebooks`, added 2025-08-11) hold sample files for McStas, `3-mcstas/lbco.laz` and `si.laz`.
Their squared structure factors give B iso 0.790 for La, Ba and Co, 1.580 for O and 0.474 for Si, exact to the digits
of the files.

- The school's 2025 data (`lbco-si-mcstas-dmsc2025.xye`) belong to these files: with La, Ba and Si held at those
  values edi finds O 1.586(36) and Co 1.17(13).
- The data of this example do not: with the same values held, edi's Rwp rises from 4.58 to 5.75 % and
  edi finds O 2.540(36).

`fit.pcr` is the input with every start value and `fit.sum` the result. `fit.dat` is written from the measured
points of the example's fixed copy in `tests/fixtures/projects`: six comment lines and the included points, position, intensity and s.u. To repeat the run, from the repository's root:

```
python tests/fixtures/example_catalogue/present_model_inputs.py knowledge/fitting/fullprof/pd-neut-tof_lbco-si-mcstas/present-model run
cd run && printf 'fit\n\n' | fp2k
```

- experiment file of the fixed copy `25ebd1dd9a98353cd127f26c0521dfe9702e3e4ed2f012dbabe43b17f973a511`
- `fit.dat` `debc0d2fc12e1bcb1061311534ea72c4f0caf6e57ac3997e6fc6d969cb961544`
- `fit.pcr` `b26990b893aa49d0a3ddef1b970dd8114ca22a106f704b45ea0b7ca23229c5e4`
- `fit.sum` `eca843a7cb9c8e9f7dcb80359a4f8229bdf37c79a1ca24de6a6bfe71c6634d72`
- `lbco.laz` `c9d805e0d267acb84a3a0ca83a055025175f768a0cc4ff816ee2d06cf3676924`
- `si.laz` `769d31d0e2895f3e9b708137a6f790b26c3d96b86910bd1042f79b5f0a1fd0dd`
