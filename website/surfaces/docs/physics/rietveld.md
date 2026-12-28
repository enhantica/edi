---
icon: fa5/chart-area
template: physics.html
---

# Rietveld method

The Rietveld method compares a calculated powder pattern with measured intensities over the included observations. It fits a crystallographic model together with the relevant experiment parameters.

## Calculated powder pattern {#eq-rietveld-pattern}

A useful decomposition is

$$
y_i^{\rm calc}=b(x_i)+\sum_p s_p\sum_{h\in p}m_h\,L_h\,P_h\,A_h\,O_h\,|F_h|^2\,\Omega_p(x_i-x_h).
$$

Here $p$ labels a linked phase, $s_p$ its scale, $h$ a reflection, $m_h$ multiplicity, $L_h$ the geometry-dependent Lorentz factor, $P_h$ polarization where applicable, $A_h$ absorption, $O_h$ preferred orientation, $F_h$ the structure factor, $\Omega$ the selected peak profile and $b$ the background. This is a model decomposition: factors that do not apply to the selected experiment are unity, and instrument-specific intensity-unit conventions are carried with its scale.

Follow the terms to [crystallography](crystallography.md), [scattering](diffraction.md), [profiles](profiles/index.md), [absorption](corrections/absorption.md), [orientation](corrections/orientation.md), [Lorentz/polarization](corrections/intensity.md) and [background](background.md). Single-crystal reflection calculations use the corresponding integrated-intensity model, not a powder-profile sum.

## Least-squares objective {#eq-weighted-residual}

$$
r_i(\mathbf p)=\frac{y_i^{\rm calc}(\mathbf p)-y_i^{\rm obs}}{\sigma_i},\qquad
S(\mathbf p)=\sum_{i\in\mathcal I}r_i^2.
$$

$\mathcal I$ is the included observation set and $\sigma_i>0$ its standard uncertainty. Reversing every residual's sign leaves $S$ unchanged. The displayed observed-minus-calculated difference curve can therefore have the opposite sign to the solver residual.

Only independent free parameters are optimisation variables. Symmetry, constraints, the selected experiment and model type determine which quantities are independent and affect the observations. See [minimization](minimization.md).

## Single and joint fitting {#joint-fitting}

A single fit uses one experiment. A joint fit combines the residuals of several experiments, sharing their common structural quantities while retaining experiment-specific terms. If experiment weights $v_e$ are applied, its residual block is multiplied by $\sqrt{v_e}$ and its objective contribution by $v_e$.

Inspect each experiment after a joint fit. Combined agreement can hide a systematic mismatch in one dataset. [Reliability factors](reliability.md) distinguish per-experiment and pooled summaries.

## Sequential and independent scans {#scan-fitting}

Both scan modes run a sequence of fits against a template experiment. Their distinction is the starting model, not parallel execution. See the [fitting-mode guide](../user-guide/analysis-workflow/analysis.md#fitting-modes).

### Sequential scans {#sequential-scans}

Each dataset starts from the preceding fitted result. This carries the evolving model forward through the series.

### Independent scans {#independent-scans}

Every dataset starts from the same template values, so the starting model does not depend on the preceding fit.

## Intensity extraction {#intensity-extraction}

Le Bail and Pawley take each reflection's intensity from the measured pattern instead of calculating it from the atoms. For such a structure the product $s_p\,|F_h|^2$ in the [calculated pattern](#eq-rietveld-pattern) holds one extracted value per reflection, so the atoms, displacements, moments and the phase scale do not enter; the cell, profile, background and zero still do. The exception is a Pawley structure whose intensities are all held, as a FullProf phase with fixed relative intensities imports: the held values, $|F_h|^2$ converted from the file's intensities by dividing out multiplicity and the Lorentz factor at the starting cell, keep their ratios and have no s.u., and the phase scale $s_p$ enters and can be fitted. The method is chosen per structure: see [calculation method](../user-guide/analysis-workflow/structure.md#calculation-method). One value is kept per set of Laue-equivalent reflections, in the units of $|F_h|^2$, so it compares directly with a Rietveld value. R<sub>Bragg</sub> and weight fractions are not defined for an extracted structure.

### Le Bail intensity extraction {#le-bail-intensity-extraction}

Between fit steps every intensity takes its share of the measured net counts:

$$
|F_h|^2 \leftarrow |F_h|^2\,\frac{\sum_i p_{hi}\,r_i}{\sum_i p_{hi}},\qquad
r_i=\frac{y_i^{\rm obs}-b_i}{y_i^{\rm calc}-b_i}.
$$

$p_{hi}$ is reflection $h$'s calculated contribution at point $i$, $b_i$ the background and $y_i^{\rm calc}$ the calculation of all structures together. A point below the background counts with its negative net, as in FullProf: clamping it at zero inflates weak reflections. The cell, profile, background and zero are fitted by least squares with the intensities held. Exactly overlapping reflections keep the ratio they start with. Le Bail intensities have no standard uncertainty and are not counted as fitted parameters.

### Pawley intensity extraction {#pawley-intensity-extraction}

Every intensity is a linear parameter of the least-squares fit, fitted together with the cell, profile, background and zero, unless all of a structure's intensities in an experiment are held, when they stay at their values, without an s.u., and its phase scale can be fitted instead. Reflections that coincide for every allowed cell share one parameter. Reflections that only nearly overlap are pulled towards equal shares, a pull that matters only where the data cannot separate them. No intensity goes below zero. The fit gives a standard uncertainty for each intensity above zero; one held at zero has none.

The distinction is described in the [IUCr intensity-extraction overview](https://onlinelibrary.wiley.com/iucr/itc/Ha/ch4o2v0001/sec4o2o2/).

## Interpretation

Fitting improves agreement under the model and its uncertainties. Convergence does not establish that the phase model, background, calibration or uncertainty estimates are correct. Use the [practical fit assessment](../user-guide/analysis-workflow/analysis.md#fit-quality) and retain the starting project.

## References

1. McCusker, L. B., Von Dreele, R. B., Cox, D. E., Louër, D. & Scardi, P. (1999). *Rietveld refinement guidelines*. **Journal of Applied Crystallography**, 32, 36–50.
2. Le Bail, A., Duroy, H. & Fourquet, J. L. (1988). *Ab-initio structure determination of LiSbWO6 by X-ray powder diffraction*. **Materials Research Bulletin**, 23, 447–452.
3. Pawley, G. S. (1981). *Unit-cell refinement from powder diffraction scans*. **Journal of Applied Crystallography**, 14, 357–361.
