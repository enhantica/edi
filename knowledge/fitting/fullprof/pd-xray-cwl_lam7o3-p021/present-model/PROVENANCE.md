# FullProf on the present model of `pd-xray-cwl_lam7o3-p021`

FullProf.2k 8.40 (Feb2026) fitted the model the example has since 2026-12-31, with Y free and X held at 0 (39 free parameters).
One run from the project's start on 2027-01-01, `printf 'fit\n\n' | fp2k`; it converged at cycle 102. No test runs FullProf.
These values are the references of `expected.json`.

| | FullProf | edi |
| --- | --- | --- |
| Rwp | 1.50 % | 1.45 % |
| La, B iso | 0.835(22) | 0.8328 |
| Ti, B iso | 0.575(31) | 0.5743 |
| O1, B iso | 0.662(159) | 0.6641 |
| cell a | 5.46216(12) | - |
| cell b | 7.73282(19) | - |
| cell c | 5.49040(13) | 5.490441 |
| Y | 0.00969(31) | - |

edi's values are those of its own fit of the same model.

`fit-parameters.txt` holds the last parameter table of FullProf's `fit.out`.

`fit.pcr` is the input with every start value and `fit.sum` the result. `fit.dat` is written from the measured
points of the example's fixed copy in `tests/fixtures/projects`: six comment lines and the included points, position, intensity and s.u. To repeat the run, from the repository's root:

```
python tests/fixtures/example_catalogue/present_model_inputs.py knowledge/fitting/fullprof/pd-xray-cwl_lam7o3-p021/present-model run
cd run && printf 'fit\n\n' | fp2k
```

- experiment file of the fixed copy `e6edc7fdb650ad6fd0ccf41669a432db8bf586eb26f1754ed5c6aad7bd25d982`
- `fit.dat` `ed8a9c0c8f0896e4cdbd1c27d1aa548e134d8f2ca37887ca920bf666424d2b54`
- `fit.pcr` `56052b07f5cbb791f3ef40c953ef1ca54fbd5194bb7d14c9fc08c2407a1fbbf9`
- `fit.sum` `044cac26a37b1a227851334a6c5c894e3279ec06d90872e7ef423acc53590f60`
- `fit-parameters.txt` `f062b06ba75dac2a6d94537b8cfe5ce83a2f221fe844b2e6d076364669530849`
