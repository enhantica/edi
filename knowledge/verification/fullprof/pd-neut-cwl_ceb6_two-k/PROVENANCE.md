# `pd-neut-cwl_ceb6_two-k` -- FullProf verification project

A pattern calculation at the end of FullProf's own fit of its example `cedif4rf`: the input is [`docs/user/cli/pd-neut-cwl_ceb6-d20/fullprof/fit.pcr`](../../../../docs/user/cli/pd-neut-cwl_ceb6-d20/fullprof/fit.pcr), whose origin that project's `PROVENANCE.md` records, with

- the moments and the mixing at the values `fit.sum` reports (`Rx` 0.302 for CeA, 0.383 for CeB, `Shape1` 0.36018) and every parameter fixed,
- `Job` 3, a pattern calculation: FullProf reads no data file, so the folder has no `.dat`, and the grid is the one the `.pcr` declares, 6 to 64° in steps of 0.05°,
- a zero background, so the `Icalc` of the `.prf` is the Bragg profile alone and there is no `.bac`,
- a scale 1000 times larger (32501 for 32.501), because FullProf writes two decimals and the strongest peak of the original scale is 5.6.

## Reproduce

FullProf.2k 8.40 (Feb2026-ILL), `fp2k` sha256 `b8cb5cdb00ef55f2fef9004ef070324a459f2fcc92ad5c4613f2ea06118c9f1f`, run on 2026-12-22: `printf 'ceb6\n\n' | fp2k` in a copy of this folder. No test runs FullProf.

## Files (sha256)

- `ceb6.pcr` `2cc52a6010bb493375c4082f7815d1aa8e4bae939106b6d09abc5c31a6978ee0`
- `ceb6.prf` `42f374b1a3667fa10b5d4753a0cb3d727267c2c4cbd20eea804f5354e5fb5d56`
- `ceb6.sum` `fc19400194b054867cc528c796688c414c9be2136b091bca9734fbcb0931d0d8`
