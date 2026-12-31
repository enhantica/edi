# Historical profile saves

The experiment file declares the version that controls profile naming. The archive stores whole project folders with their original experiment and structure bytes. The first four examples come from edi main at `065e69d93`.

| Fixture | Source |
| --- | --- |
| v1 | `tests/fixtures/multiphase/beer/reference-run/initial`, the saved two-bank BEER project |
| v2 | `docs/user/cli/pd-neut-cwl_cosio-d20_start-1/project` |
| v3 | `docs/user/cli/pd-neut-cwl_cosio-d20_2k/project. It includes the saved FCJ aliases and their constraint` |
| v4 | `tests/fixtures/background_estimate/projects/fitted-auto-chebyshev` |
| v5 | The complete pre-rename Crysta DREAM save in the adjacent project_schema_history fixture. It carries released settings and its real saved fit. |

`generate.py` took the stored parameter, relation, observation and fit regression pins before the naming change. It used the retained edi `cc858954a` extension from the legacy migration replay, with its scoped loader relink. For v1 only, the capture first transcribed the old size and strain suffixes and schema markers in a scratch copy. The new gate opens the original v1 bytes. All five captured projects performed a fit. The migration test expects their measured coordinates and weights exactly, then compares pre-fit and fitted profiles and fitted values to the frozen predecessor results.

The v2 and v3 fitted endpoints are regression pins from edi `e821eafd2dce96b7d909f652f48a462aadad5ded` (Linux run 52881931859, native artifact 18297652626, crysta `2f5fbbb268c5b8c107dd03dd9259ade3d348b6dd`, `OMP_NUM_THREADS=1`). The generator opens the byte-exact historical projects and checks their pre-fit profiles before recording the terminal fits. The v2 fit ended after 10 iterations and the v3 fit after 7. The test recomputes reduced χ² from the archived observations, weights and terminal curves under ADR-0124. Each fitted D20 value is compared within one archived standard uncertainty.

Refresh just these endpoints with the named edi extension by running `python tests/fixtures/profile_schema_history/generate.py --refresh-d20-endpoints`.
