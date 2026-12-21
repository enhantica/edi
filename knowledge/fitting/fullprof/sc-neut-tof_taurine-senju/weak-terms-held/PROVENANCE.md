# FullProf Taurine fit with 24 weak directions held

This independent 111-direction fit uses the parent archive's SENJU observations
and starting values. The 23 beta terms below two standard uncertainties in the
parent archive are fixed at zero. H22 fractional x, also below two standard
uncertainties in that archive, is fixed at its starting value of 0.00169.
H21 beta12 remains free. In this fit it is −0.0028130452 ± 0.0013551782,
or 2.076 standard uncertainties.

FullProf.2k 8.50 (Jun2026, ILL JRC) converged in 40 cycles. Pooled weighted
sum of squares uses all 947 printed reflections with positive uncertainty,
summing `((Gobs - Gcal) / Sigma)^2` from `fit.prf`. The held values and
file digests are recorded in `reference.json`. The saved input and profile
strip trailing whitespace.

To replay, copy `fit.pcr` and the parent `start.int` as `fit.int` into a scratch
directory. From that directory run `printf 'fit\n\n' | fp2k`. Automatic
parameter coding is disabled in this input so the beta holds stay fixed.
