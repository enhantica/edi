# Historical profile saves

The experiment file declares the version that controls profile naming. The archive stores whole project folders with their original experiment and structure bytes. The first four examples come from edi main at `065e69d93`.

| Fixture | Source |
| --- | --- |
| v1 | `tests/fixtures/multiphase/beer/reference-run/initial`, the saved two-bank BEER project |
| v2 | `docs/user/cli/pd-neut-cwl_cosio-d20_start-1/project` |
| v3 | `docs/user/cli/pd-neut-cwl_cosio-d20_2k/project. It includes the saved FCJ aliases and their constraint` |
| v4 | `tests/fixtures/background_estimate/projects/fitted-auto-chebyshev` |
| v5 | A pre-rename edi `save_as` of `docs/user/cli/pd-neut-cwl_lab6-11b-echidna_tch-fcj/project` from the same main revision. It has a nonzero phase size width and nonzero FCJ coefficients. |

`generate.py` took the stored parameter, relation, observation and fit regression pins before the naming change. It used the retained edi `cc858954a` extension from the legacy migration replay, with its scoped loader relink. For v1 only, the capture first transcribed the old size and strain suffixes and schema markers in a scratch copy. The new gate opens the original v1 bytes. All five captured projects performed a fit. The migration test expects their measured coordinates and weights exactly, then compares pre-fit and fitted profiles and fitted values to the frozen predecessor results.
