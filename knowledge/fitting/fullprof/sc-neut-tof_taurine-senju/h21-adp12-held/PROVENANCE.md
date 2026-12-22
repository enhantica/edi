# FullProf Taurine fit with H21 beta12 held

This fit supplies the objective for the 110-direction model with the 24
holds in the adjacent `weak-terms-held` archive plus H21 beta12 at zero.
Crysta issue #367 tracks the uncertainty difference when H21 beta12 is
free. The ordinary edi fit gave −0.0023649827 ± 0.0014645784. The FullProf
fit with the same other 24 holds gave −0.0028130452 ± 0.0013551782.

The control removes H21 beta12's code from `weak-terms-held/fit.pcr` and
renumbers later codes. FullProf.2k 8.50 (Jun2026, ILL JRC) converged in 40
cycles on the parent archive's SENJU observations. The weighted sum of
squares sums the squares of the printed `DIF/Sigma` column over the 947
observations with positive uncertainty.

To replay, copy this `fit.pcr` and the parent `start.int` as `fit.int` into
a scratch directory. From that directory run `printf 'fit\n\n' | fp2k`.
The receipt records digests for the input and the generated profile.
