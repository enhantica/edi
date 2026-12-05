# Lognormal cylinders

This reproduces the size-only cylinder series in §V and Fig. 5 of Ectors et al. (2017). The paper uses area-weighted
diameters of 10 and 50 nm, height-to-diameter ratios of 0.25, 0.5, 1, 2 and 4, and volume-weighted dimensions 1.2 times
the area-weighted dimensions. The acceptance limit is their 10% relative criterion, applied to all four dimensions in
each case. The authors report the largest discrepancy for the 50 nm cylinder with H/D = 4, outside their criterion.
[Paper](https://doi.org/10.1017/S0885715617000070)

`python generate.py OUTPUT_DIRECTORY` creates the ten starting projects. The synthetic pattern uses the trigonal
Portlandite cell in hexagonal axes, neutral-atom IT92 factors, a single Cu K-alpha1 wavelength of 1.54056 Å, and the
7–75° 2θ grid at 0.01° steps. The scan geometry, reflection weights and equal point uncertainties specify this
reproduction. The starting fit varies the phase scale, diameter, height and distribution ratio, with the three size
parameters initialized at 80%, 120% and 90% of their inputs, respectively.
[Portlandite coordinates](https://soilsfacstaff.cals.wisc.edu/facstaff/barak/virtual_museum/portlandite/portlandite_data.html),
[IT92 coefficients](https://github.com/project-gemmi/gemmi/blob/master/include/gemmi/it92.hpp)

For a common size multiplier s, the number-weighted lognormal has log variance v = ln(1.2) and log mean −5v/2. Then
E[s³]/E[s²] = 1 and E[s⁴]/E[s³] = 1.2. The generator volume-weights the disk overlap times axial overlap before taking
its cosine transform. The generated signal has size broadening alone. The fit includes a fixed Gaussian instrument
variance of 10⁻⁸ deg² to keep the width positive independently of the size model. The same transform gives all
diameters at each aspect ratio by scaling reciprocal offsets.

The 10% tolerance accommodates fitting the physical profile with a double-Voigt approximation and using a finite
angular grid. Across the ten generator comparisons, increasing quadrature and FFT resolution with `--fine` changed
the signal by at most 0.121% relative L2 and shifted any fitted dimension by at most 0.083% of its input.

The following local edi fit results are diagnostics. The expected dimensions come from the inputs above.

| Input area diameter (nm) | H/D | Fit area diameter (nm) | Fit area height (nm) | Fit volume diameter (nm) | Fit volume height (nm) | Largest relative error |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | 0.25 | 9.86 | 2.48 | 11.84 | 2.98 | 1.36% |
| 10 | 0.5 | 9.53 | 4.79 | 11.80 | 5.93 | 4.67% |
| 10 | 1 | 9.46 | 9.49 | 11.80 | 11.83 | 5.39% |
| 10 | 2 | 9.51 | 19.04 | 11.79 | 23.62 | 4.93% |
| 10 | 4 | 9.57 | 38.31 | 11.78 | 47.15 | 4.32% |
| 50 | 0.25 | 48.30 | 12.13 | 58.94 | 14.80 | 3.39% |
| 50 | 0.5 | 47.01 | 23.60 | 58.82 | 29.53 | 5.99% |
| 50 | 1 | 46.86 | 46.98 | 58.85 | 59.00 | 6.28% |
| 50 | 2 | 47.15 | 94.45 | 58.85 | 117.89 | 5.70% |
| 50 | 4 | 47.48 | 190.22 | 58.80 | 235.57 | 5.03% |
