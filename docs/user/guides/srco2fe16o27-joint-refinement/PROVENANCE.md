# SrCo₂Fe₁₆O₂₇ and CoFe₂O₄

M. I. Mørch and M. Christensen, *J. Appl. Cryst.* **56**, 597–602 (2023), supply the patterns, weights, signed
magnetic structures and calculated TOPAS profiles in `CIFs/pdCIF_SrCo2Fe16O27.cif` in the CC BY 4.0
supplementary archive. The archive SHA-256 is
`bc2d1a0939c5951dabc763f1e67f867efd6843ce9f6d77020bed05f7285029c6`.
[Publication and supplement](https://doi.org/10.1107/S1600576723002133)

`build_srco2fe16o27_superhrpd.py` reads the four published observation loops from the archive and converts each
weight to the observation uncertainty, σ = 1/√w. The project uses all 173,149 observations. The named magnetic
structures contain the nuclear atom parameters of the corresponding published phases. The free Co moment
components are tied to 0.6 times their Fe partners.

The `seed` directory records the experiment settings and the shared-phase model. The six independent TOF width
coefficients were released in each bank. Terms for sample size and strain have the same powers of d and remained
held during this instrument fit. The numerical peak cutoff is chosen by comparing fixed-cutoff forward
calculations on the same weights. The high-angle start also uses a refined timing law and pulse rates and a
12-term Chebyshev background. The released profile residuals and the Edi start residuals are from the same
weighted Rwp formula on the deposited grid.
