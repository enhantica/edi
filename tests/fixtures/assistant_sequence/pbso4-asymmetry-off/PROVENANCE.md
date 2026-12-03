# Joint PbSO₄ with asymmetry fixed

FullProf.2k 8.40 (Feb 2026, ILL) was run on 1 December 2026. The executable
was `$HOME/Applications/fullprof/fp2k`, SHA-256
`b8cb5cdb00ef55f2fef9004ef070324a459f2fcc92ad5c4613f2ea06118c9f1f`.

The input came unchanged from
`knowledge/fitting/fullprof/pd-neut-xray-cwl_pbso4-d1a-lab/asymmetry-off`.
The archived control already has profile output enabled. In a scratch
directory with those three inputs, the command was
`printf 'fit\n\n' | "$HOME/Applications/fullprof/fp2k"`.

| File | SHA-256 |
| --- | --- |
| `fit.pcr` | `07022611dc2dd72bf027eba3cc2fecce1cde9138b1610d47904a01efb8fa7477` |
| `fit_1.dat` | `9719cfa28a7ef039147580bc13ff192b6cff618ae93cc9f9ad1ffab0a536a2d8` |
| `fit_2.dat` | `e803994d3eaa1e2732d2902e6a535195c9ba2a6eef014b1e9dc4464fea70271b` |
| `fit_1.prf` | `f5d866b27ca8210635b20b64b380221a681bca1bf81368f2484bdd3c7f1734b1` |
| `fit_2.prf` | `198250301e5cbd2bf37fea1f16bfdea2cd33fb6fbbd5b17767a48c337aa70209` |
| `fit.out` | `55c96d5d8aa3303d29d54f97a7a02a342ca8b99443518139346b416eef59a434` |
| `fit.sum` | `a4d692432f32795e3dc521418509bcadc1d56d826e6079a7e35ebe8fd612a43a` |

The terminal parameter table in `fit.out` reproduces all 45 entries of
the archived `reference.json`, including their printed uncertainties. The
terminal `fit.sum` repeats the archived least-squares Rwp for both banks.
Matching `Ycal` to the input observations gives 2,910 d1a observations and
5,799 lab observations. The FullProf control uses `W_PAT 1 1`. Its independent
profile residuals are pooled again using the weights read from the staged
edi project's analysis file, 0.5 for d1a and 0.5 for lab. Both weights are
applied as written. The relative weights, fitted parameter minimum and Rwp
are invariant under this common scaling. The absolute reduced chi-square
is halved. With a calculated-intensity half-step of 0.005 and N minus P of
8,664, the reference reader gives [4.665583, 4.667189] for the comparison.
Unit weighting would give [9.331167, 9.334377]. The pooled Rwp is 0.089596
from the rounded profiles, within 0.2% of the archived fraction 0.089418.
The gate adds the approved 1% relative fit tolerance.
