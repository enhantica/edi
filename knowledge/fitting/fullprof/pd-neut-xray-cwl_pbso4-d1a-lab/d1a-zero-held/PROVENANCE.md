# FullProf joint fit with the D1A offset held at zero

This independent 50-direction fit keeps the Bérar–Baldinozzi asymmetry
terms free and fixes the D1A two-theta offset at zero. Edi issue #545 tracks
the offset difference with asymmetry enabled. The ordinary free-offset
fit gave −0.0031723535 ± 0.0017354906 degrees in edi and −0.010655819 ±
0.002226575 degrees in FullProf. With asymmetry disabled, the fits gave
−0.10707532 and −0.10734424 degrees, respectively. Edi ADR-0096 describes the
two Bérar–Baldinozzi forms.

The catalogue PCR writer fixed the D1A offset at its starting zero before
assigning code numbers. The other directions and both observation files
match the parent archive. FullProf.2k 8.50 (Jun2026, ILL JRC) converged in
81 cycles. Pooled Rwp is the square root of the residual sum divided by
the observed weighted sum. The calculation uses the FullProf profiles and
the parent archive's observations and uncertainties for all 8709 points.

To replay, copy this `fit.pcr` and the parent `fit_1.dat` and `fit_2.dat`
into a scratch directory. From that directory run `printf 'fit\n\n' | fp2k`.
The receipt records digests for the inputs and the generated profiles.
