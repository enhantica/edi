# Sample broadening references

`generate_gsas.py` runs GSAS-II in `tools/deps/gsas-ii` with zero fit cycles. It
records the pinned commit, lock digest, input digests, grid and calculated
intensity digests, and both GPX file digests. The import copy uses equivalent
serialization for arrays with no masked points. The profiles are `ycalc`.

`generate_fullprof.py` runs `fp2k` on three examples from the FullProf testing
archive and on constructed PbSO4 cases using the repository's existing measured
companion. It sets the fitted parameter count and automatic code assignment to
zero. The manifest records the executable and its reported version, exact input
and profile digests, and stdin. The profiles are `Ycal`.

The named LaMnO₃, Hg-1223 and Pr/Ba cobaltite examples are recorded with their
original model parameters. The constructed cases change only the sample model
of the PbSO₄ control and use its recorded angular window.
