# FullProf joint fit with two lab background coefficients held

The 2026-12-21 09:20 decision keeps the lab background coefficients 3 and 6
held when their closing trial fails the D1A allowance. This independent
benchmark measures pooled Rwp for that held model.

FullProf.2k 8.50 (Jun2026, ILL JRC) ran from the original FullProf input values
with the two lab coefficients fixed at their starting value of zero. It
converged in 91 cycles. The other 49 directions were free. The two
observation files match the parent archive byte for byte.

The fitting catalogue's PCR writer generated `fit.pcr` with
`lab.background.3.coef` and `lab.background.6.coef` marked fixed before it
assigned the FullProf codes. The remaining fit inputs and the stopping
settings come from the parent archive. The archived full model and its
parameter mapping are available in the parent directory.
Replaying the unrestricted control with 8.50 reproduced the archived
per-pattern Rwp values of 4.46% for D1A and 8.65% for the lab pattern.

To replay, copy this `fit.pcr` and the parent `fit_1.dat` and `fit_2.dat` into
a scratch directory. From that directory run `printf 'fit\n\n' | fp2k`.
The original executable was `~/Applications/fullprof/fp2k`. The reference
records its digest and the digests of the PCR, observation files, summary
and generated profiles. The saved summary strips trailing whitespace.

For each pattern, `fit.sum` gives the least-squares Rwp over all non-excluded
points. Pooled Rwp is the square root of the weighted mean of the squared
bank Rwp values. Each bank's weight is the sum of
`(observed intensity / standard uncertainty)^2` over the included points.
