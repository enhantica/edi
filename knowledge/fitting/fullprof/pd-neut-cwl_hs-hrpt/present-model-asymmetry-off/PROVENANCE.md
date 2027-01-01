# FullProf on the present model of `pd-neut-cwl_hs-hrpt`

FullProf.2k 8.40 (Feb2026) fitted the model the example has since 2026-12-31, with the slope of the mixing free, 0-10 and 160-180 degrees left out and the four asymmetry coefficients fixed at 0 (28 free parameters).
One run from the project's start on 2027-01-01, `printf 'fit\n\n' | fp2k`; it converged at cycle 55. No test runs FullProf.
These values are not in `expected.json`.

| | FullProf | edi |
| --- | --- | --- |
| reduced chi-square | 2.08 | 2.098 |
| Zn, B iso | 0.179(64) | 0.1443 |
| Cu, B iso | 1.400(43) | 1.3860 |
| O, B iso | 0.944(44) | 0.9159 |
| Cl, B iso | 1.255(44) | 1.2005 |
| H, B iso | 2.396(46) | 2.3478 |

edi's values are those of its own fit of the same model.

FullProf does not converge with the asymmetry of the present model (a0, b0 and b1 free, a1 = 0), written as Asy1, Asy2
and Asy3 = -3 Asy4: it runs away from the project's start and from the result above, with relaxation factors of 0.05,
0.2 and 0.6. Its asymmetry has another form than edi's, so there is no reference for the full model.

`fit.pcr` is the input with every start value and `fit.sum` the result. `fit.dat` is written from the example's experiment
file: six comment lines and the included points, position, intensity and s.u. To repeat the run, from the repository's root:

```
python tests/fixtures/example_catalogue/present_model_inputs.py knowledge/fitting/fullprof/pd-neut-cwl_hs-hrpt/present-model-asymmetry-off run
cd run && printf 'fit\n\n' | fp2k
```

- experiment file `8148ba2e5beaa5321cc783c6531d1a8876ccc5be80747ddac9c8f22fcaa60716`
- `fit.dat` `fc043b5b554a4518a0d76b5ba4ed115fbbc44e5aa5da5331343d304c39d204c0`
- `fit.pcr` `4f880d542f39688f17b5102828d85eb10e3325fd72fb787ef1002e0f26009b65`
- `fit.sum` `cbd0661cf9cf2c0f44eebc27454d334d2d25d0607ba986914437b19249e37813`
