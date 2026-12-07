# SrCo₂Fe₁₆O₂₇ and CoFe₂O₄

M. I. Mørch and M. Christensen, *J. Appl. Cryst.* **56**, 597–602 (2023), supply the patterns, weights, signed
magnetic structures and calculated TOPAS profiles in `CIFs/pdCIF_SrCo2Fe16O27.cif` in the CC BY 4.0
supplementary archive. The archive SHA-256 is
`bc2d1a0939c5951dabc763f1e67f867efd6843ce9f6d77020bed05f7285029c6`.
[Publication and supplement](https://doi.org/10.1107/S1600576723002133)

`build_srco2fe16o27_superhrpd.py` reads the four published observation loops from the archive and converts each
weight to the observation uncertainty, σ = 1/√w. The published and Edi weighted profile residuals in this guide
are calculated on those same 173,149 observations.

The neutron banks link to the same pair of magnetic structures. Selected Co moment components are tied to 0.6
times their Fe partners. The starting Fe7 magnitude is 4.9994 μB. The synchrotron links to nuclear copies of the
two phases with identical site parameters and independent cells. The separate cell starts come from fitting the
synchrotron data in GSAS-II, following the temperature treatment in the publication’s supplement. The
crystallographic site letters identify the published coordinates in the Cmcm and I4₁/amd settings.

The joint starting model incorporates the independently fitted TOF bank profiles. The Gaussian and Lorentzian
sample broadening terms share powers of d with the effective instrument width terms. The model uses one
coefficient for each such power per bank. The numerical peak cutoffs come from fixed-cutoff comparisons on
the same observations. The synchrotron background ordinates and the two phase scales were fitted to the
entire measured grid, using 20 fixed, geometrically spaced knot positions. A c-axis March–Dollase fit gave
the hexaferrite texture ratio 0.97490. Each phase has one scale per bank.

The saved starting values come from the converged simultaneous refinement. The model varies the hexaferrite cells and magnetic components together with the per-pattern profiles, scales and backgrounds. The spinel basal lattice lengths stay equal at their instrument-calibrated starts in each radiation model. The synchrotron Gaussian variance uses a fixed positive minimum and a fitted width coefficient. Its two dependent Caglioti coefficients are recorded as constraints in the project.
