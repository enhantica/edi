---
icon: fa5/magnet
template: physics.html
---

# Magnetic structures

EasyDiffraction calculates and fits commensurate magnetic structures from unpolarised neutron powder data, at constant wavelength and in time of flight. One structure carries both the nuclear and the magnetic scattering: one set of atoms and one scale, not a separate magnetic phase.

!!! note "Current coverage"

    The calculation covers commensurate structures, with $\mathbf k=0$ or a non-zero $\mathbf k$, and with one arm or several arms of the star of $\mathbf k$. When a magnetic space group's operations form no setting of the space-group table, as for a type IV group, its symmetry comes from the operators alone. A magnetic CIF (`.mcif`) opens as a magnetic structure. Incommensurate structures and [polarised diffraction](diffraction.md#polarised-diffraction) are not available yet. A neutron single-crystal experiment linked to a magnetic structure adds the magnetic intensity $|\mathbf M_\perp|^2$ to each reflection, and its fit can free the moments.

## The magnetic cell {#magnetic-cell}

A magnetic structure is stored in its magnetic cell, as magCIF writes it. The cell, every atom, the operators and the centring vectors all belong to that cell, and reflections are integer $hkl$ of it. The parent space group and its propagation vectors are recorded with the structure; each vector must be one the magnetic cell can carry.

## Magnetic symmetry {#magnetic-symmetry}

Each operator of the magnetic space group is a spatial operation $\{R|\mathbf t\}$ with a time-reversal sign $\theta=\pm1$, written as, for example, `x,y,z,+1`.

Symmetry limits the moment a site can carry. Written in lattice-vector components $\mu_i=M_i/a_i$, a moment is allowed when every signed operation that fixes the site leaves it unchanged:

$$\theta\,\det(R)\,R\,\boldsymbol\mu=\boldsymbol\mu.$$

The components this leaves dependent or fixed are not fitted independently, as with symmetry-fixed coordinates. The derived form is shown as the site's symmetry form, for example `Mx,My,Mz` or `0,My,0`.

## Moment components {#moment-components}

A moment is stored and fitted in crystal-axis components, in Bohr magnetons along unit vectors parallel to $\mathbf a$, $\mathbf b$ and $\mathbf c$. It can also be shown in two other forms:

- **Cartesian**, in magCIF's frame: $x$ along $\mathbf a$, $z$ along $\mathbf c^*$, and $y$ completing a right-handed set.
- **Spherical**: the modulus, the polar angle from $+z$, and the azimuthal angle from $+x$ around $+z$.

After a fit, the uncertainties of the derived values come from the fit's covariance, including correlations. Before a fit they are propagated as if the crystal-axis components were uncorrelated. A value the moment does not determine, such as the angles of a zero moment, has no uncertainty.

## Magnetic form factor {#eq-magnetic-form-factor}

With $s=\sin\theta/\lambda$,

$$f(s)=\langle j_0\rangle(s)+C_2\langle j_2\rangle(s)+C_4\langle j_4\rangle(s)+C_6\langle j_6\rangle(s),$$

where each higher $\langle j_n\rangle$ carries its $s^2$ factor, using the coefficients of International Tables Vol. C §4.4.5. Each atom type chooses an approximation:

| Approximation | Terms used |
| --- | --- |
| `j0` | $\langle j_0\rangle$ alone |
| `dipole` | $\langle j_0\rangle+C_2\langle j_2\rangle$ |
| `beyond_dipole` | All four terms |

$C_2$, $C_4$ and $C_6$ are parameters that can be fitted. A coefficient the approximation does not use is ignored, and one whose term the ion's table lacks must stay 0. The model carries no convention for the Landé factor $g$: $C_2=2/g-1$ for a moment counted against $J$, and $1-2/g$ against $S$.

## Magnetic structure factor {#eq-magnetic-structure-factor}

Over the atoms of the magnetic cell, with the same phase sign and [displacement factor](displacement.md) as the [nuclear structure factor](diffraction.md#eq-nuclear-structure-factor),

$$\mathbf M(\mathbf h)=p\sum_j o_j f_j(s)\,T_j(\mathbf h)\,\theta_j\det(R_j)\,(A R_j A^{-1})\,\mathbf m_j\,\exp[2\pi i\,\mathbf h\cdot\mathbf r_j].$$

Here $p=2.695$ fm per Bohr magneton, $o_j$ is occupancy, $\mathbf m_j$ the site's moment, and $A$ takes lattice components to Cartesian ones. Only the component perpendicular to the scattering vector contributes:

$$\mathbf M_\perp=\mathbf M-(\hat{\mathbf e}\cdot\mathbf M)\,\hat{\mathbf e}.$$

## Intensity {#eq-magnetic-intensity}

For unpolarised neutrons, the nuclear and magnetic parts add without interference:

$$I\propto|F_N|^2+|\mathbf M_\perp|^2.$$

The magnetic intensity uses the same profile, scale and corrections as the nuclear one, so both share every instrument model. With every moment at zero, the pattern equals that of the same structure without magnetic categories. X-ray experiments use the nuclear rule only.

A reflection is generated when either its nuclear or its magnetic sum over the stabiliser of $\mathbf h$ is non-zero, so purely magnetic reflections are included.

## Which magnetic reflections are calculated {#magnetic-reflection-range}

The magnetic form factor falls with $s$, so short-$d$ magnetic reflections add little while still costing time. Each mode sets one $d$, and nothing magnetic is calculated below it. In the **Auto** mode, a structure whose ions use $\langle j_0\rangle$ alone takes

$$d_{\min}=\frac{1}{2s_c},$$

$s_c$ being the $s$ from which every ion's form factor stays below 1 % of its largest value up to $s=6$ Å⁻¹, a lower lobe included. An ion whose $\langle j_0\rangle$ is still over 1 % at $s=6$ Å⁻¹ leaves the structure uncut: Co²⁺, for example, tends to its constant term of 1.8 %. For Ti²⁺ the form factor first falls below 1 % at 0.873 Å, its negative lobe rises over 1 % again, and $d_{\min}$ is 0.509 Å, at the short-$d$ end of that lobe. The intensity goes with $f^2$, so a reflection left out has under $10^{-4}$ of the intensity it would have at the strongest form factor; whether that is below a pattern's noise depends on the phase scale and the point uncertainties, so a pattern where it matters takes Manual or Full. A reflection that the structure's nuclear part also reaches is kept for that part alone, with no magnetic part. An ion with a non-zero or fitted $C_2$, $C_4$ or $C_6$ keeps every reflection, as $s^2\langle j_2\rangle$ falls much more slowly; a coefficient fixed at zero adds nothing and does not stop the cut. A Le Bail or Pawley structure, whose intensities come from the pattern, is never cut, in any mode.

In the **Manual** mode the lowest $d$ is typed for each linked structure, as FullProf's `DLIM`. Importing a FullProf `.pcr` with `DLIM`, on the phase name or in its `COMMANDS` block, sets it for each pattern, and exporting writes it back. Choosing Manual starts from the derived $d$, or from the smallest $d$ the calculation of the measured range reaches when nothing is derived, so the pattern does not change. The **Full** mode calculates every magnetic reflection, with no limit. Below the limit a reflection that also scatters from the nuclei stays, with its nuclear part alone. The Magnetic reflections group on the experiment's Extra tab shows the $d$ in use in each mode (with Full, or when Auto derives no $d$, the smallest $d$ of the measured axis as the chart shows it: Bragg's law on the highest measured angle without the zero offset, or the time-of-flight calibration) and how many magnetic reflections it keeps: those the calculated pattern paints, each over its own peak width, on at least one point outside the excluded regions (0 for a disabled structure). For a Le Bail or Pawley structure it counts every reflection the pattern paints, since their stored intensities hold the nuclear and magnetic parts together and Min $d$ does not apply to them. Its tooltip gives the number with no limit. In Python the same number is `LinkedStructure.magnetic_reflections`. The limit is a powder pattern's: a single crystal lists its measured reflections, so the group is not shown there and a single-crystal link stays Auto.

## Nuclear and magnetic parts of a pattern {#nuclear-and-magnetic-parts}

Each structure's curve is also available in two parts. The magnetic part is the same profile drawn from $|\mathbf M_\perp|^2$ alone, and the nuclear part is the net curve less it, so the two add up to the net curve exactly. Each reflection records its nuclear $|F|^2$, its $|F_{M\perp}|^2$ and their total.

## Fitting moments {#fitting-moments}

Moment components and form-factor coefficients are fitted with analytical derivatives, like other structural parameters. Freeing either on X-ray data is refused, because X-rays do not measure them here.

The magnetic intensity is quadratic in the moment, which makes $\mathbf M=0$ hard for an ordinary step to reach: near zero, the step grows as $1/M$ and overshoots. This matters above an ordering temperature. By default, once a fit is nearly finished, each iteration therefore also tries every free moment component at exactly zero together, and keeps that point when $\chi^2$ is lower. `_minimizer.moments_near_zero` chooses this behaviour (`try_exact_zero`) or leaves the moments free to move (`keep_free`).

See [minimization and uncertainty](minimization.md) for the fit itself and [Magnetic moments](../application/structure/magnetic-moments.md) for the application's controls.

## References

1. Blume, M. (1963). Polarization effects in the magnetic elastic scattering of slow neutrons. *Physical Review*, 130, 1670. [doi:10.1103/PhysRev.130.1670](https://doi.org/10.1103/PhysRev.130.1670).
2. Brown, P. J. (2006). Magnetic form factors. *International Tables for Crystallography*, Vol. C, §4.4.5.
3. Perez-Mato, J. M. et al. (2015). Symmetry-based computational tools for magnetic crystallography. *Annual Review of Materials Research*. [doi:10.1146/annurev-matsci-070214-021008](https://doi.org/10.1146/annurev-matsci-070214-021008).
