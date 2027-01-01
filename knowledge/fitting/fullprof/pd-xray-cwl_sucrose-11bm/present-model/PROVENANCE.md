# FullProf on the present model of `pd-xray-cwl_sucrose-11bm`

FullProf.2k 8.40 (Feb2026) fitted the model the example has since 2026-12-31, with U and V free, as a Le Bail fit (30 free parameters).
One run from the start values of `docs/user/cli/pd-xray-cwl_sucrose-11bm/fullprof/le-bail.inp` on 2027-01-01, `printf 'fit\n\n' | fp2k`; it converged at cycle 33. No test runs FullProf.
These values are not in `expected.json`.

| | FullProf | edi |
| --- | --- | --- |
| Rwp | 4.84 % | 4.59 % |
| cell a | 10.810325(4) | 10.810278(10) |
| cell b | 8.664517(3) | 8.664454(7) |
| cell c | 7.715818(3) | 7.715770(7) |
| cell beta | 102.98308(2) | 102.98322(5) |
| U | 0.003088(42) | - |
| V | -0.000468(6) | - |
| W | 0.0000256(3) | - |
| Y | 0.001839(16) | - |

edi's values are those of its own fit of the same model. Cell a differs by 0.000047: 11 s.u. of FullProf, 4.7 of edi and
4.4 of both together.

`fit-parameters.txt` holds the last parameter table of FullProf's `fit.out`, with the s.u.; `fit.sum` gives the cell with
five decimals and no s.u.

`fit.pcr` is the input with every start value and `fit.sum` the result. `fit.dat` is written from the example's experiment
file: six comment lines and the included points, position, intensity and s.u. To repeat the run, from the repository's root:

```
python tests/fixtures/example_catalogue/present_model_inputs.py knowledge/fitting/fullprof/pd-xray-cwl_sucrose-11bm/present-model run
cd run && printf 'fit\n\n' | fp2k
```

- experiment file `8d4f47dd598d991ce3a1e3761dc5c5cf45df0034713c3ebf8a60da9a115a7672`
- `fit.dat` `516996fc3e3a7deaf3dde6155f69d450f02c4797142c7e430ae4923a3de6e26a`
- `fit.pcr` `cf156a7010a3f857c18b8bb0f1ee1f2e85e2fffdcea284efb9c17e1520e2c02e`
- `fit.sum` `3603a02c08a4ad6c284ca42e66152747dc705a1077edb826e3a3627d10048dbc`
- `fit-parameters.txt` `74e35d3796935d6756ea72a0e1bb67f8511b26cb8a798f85b3dd3eeaf947722c`
