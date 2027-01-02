# Projects saved by released versions

Each folder is what one published version of edi saved, with the numbers it calculated in `expected.json`.
The tests open these projects with today's program and compare.

The `fitted_` projects are examples that the release fitted after their data were cut; `start` has the values before the fit.

Write a new folder from the published wheel: `python -I tests/fixtures/released_projects/generate.py 26.21 WHEEL`.
With a new release, renew `LAST_RELEASE` and `RELEASE_READS` in `tools/data/build_collection.py` too.
Never write a folder again with today's program: it would only prove that today's program agrees with itself.

`not_measured` starts with 26.20.2, because earlier versions do not open a point without an uncertainty.
With names of projects after WHEEL only those are written again.
The sets of 26.17, 26.18.2 and 26.20 have no checksum of their wheel and no free parameters in `expected.json`.
