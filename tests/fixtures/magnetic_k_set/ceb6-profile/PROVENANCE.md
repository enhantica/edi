# CeB6 profile comparison

The measured fits use the four conjugate propagation-vector rows in the
FullProf Suite example `FP_tests/cedif4rf.pcr` and the adjacent measured data.
The crysta fixture generator `tests/fixtures/magnetic_k_set/ceb6_profiles.py`
captures both profiles with FullProf.2k 8.50 (Jun2026-ILL JRC). The reference
records the executable, input, profile, and native-project hashes.

The `npr5-only` input changes the global and phase `Npr` from 7 to 5.
The archived Bérar–Baldinozzi coefficients remain active. The
`npr5-asymmetry-off` control additionally sets `Asy1` and `Asy2` to zero.
Both cases use the measured observations and fixed experimental parameters.
Edi maps the Npr 5 widths and mixing to its native pseudo-Voigt profile, with
Bérar–Baldinozzi coefficients mapped as in ADR-0096 when present.

The two fitted moment components describe the same two independent Fourier
coefficients as the PCR. The other components follow from the conjugate
waves and the stored relations. The test uses the same 5% relative Rwp
criterion as the existing FullProf asymmetry-off comparison, and checks Rexp
at the summary's printed precision and both coefficients at their reported
standard uncertainties.
