---
icon: fa5/stopwatch
template: physics.html
---

# Time-of-flight peak profiles

Let $\delta=t-t_h$ in microseconds. The bank geometry supplies the wavelength of each reflection; [calibration](../calibration.md#eq-tof-calibration) maps spacing to the peak centre.

## Gaussian and Lorentzian width terms {#eq-tof-widths}

$$\sigma_G^2(d)=v_0+(v_1+\mathrm{strain}_G)d^2+(v_2+\mathrm{size}_G)d^4,$$

$$H_G=\sqrt{8\ln2}\,\sigma_G,\qquad
H_L(d)=\gamma_0+(\gamma_1+\mathrm{strain}_L)d+(\gamma_2+\mathrm{size}_L)d^2.$$

Here $v_0,v_1,v_2$ denote the stored variance coefficients labelled σ₀², σ₁² and σ₂²; the superscript is part of the variance notation, not an instruction to square their stored values again. The `broad_gauss_sigma_*` coefficients are variance coefficients, not standard deviations or FWHMs. `broad_lorentz_gamma_*` coefficients define Lorentzian FWHM. Keep their respective time/spacing units; see the [parameter index](../parameters.md#peak-profile).

## Symmetric pseudo-Voigt {#tof_pseudo_voigt}

`tof_pseudo_voigt` uses the [TCH width/mixing](cw.md#eq-tch), with $H_G,H_L$ in microseconds, and the symmetric unit-area pseudo-Voigt. It does not add the back-to-back exponential pulse.

## Jorgensen pulse and profile {#eq-jorgensen}

`tof_jorgensen` convolves a two-sided exponential pulse with a Gaussian. The rates are

$$\alpha(d)=\alpha_0+\alpha_1/d,\qquad \beta(d)=\beta_0+\beta_1/d^4,$$

with positive evaluated rates in inverse microseconds. Let $N=\alpha\beta/[2(\alpha+\beta)]$ and $\sigma$ be the Gaussian standard deviation:

$$\Omega_G(\delta)=N[e^u\operatorname{erfc}(y)+e^v\operatorname{erfc}(z)],$$

$$\begin{aligned}
u&=\tfrac12\alpha(\alpha\sigma^2+2\delta),&
y&=(\alpha\sigma^2+\delta)/(\sqrt2\sigma),\\
v&=\tfrac12\beta(\beta\sigma^2-2\delta),&
z&=(\beta\sigma^2-\delta)/(\sqrt2\sigma).
\end{aligned}$$

The normalisation already includes the Gaussian-convolution factors; do not reuse $N$ as if it alone normalised a bare piecewise exponential. The numerical evaluation uses stable exponential/error-function combinations to avoid overflow without changing this equation.

## Jorgensen–Von Dreele {#eq-jorgensen-von-dreele}

`tof_jorgensen_von_dreele` adds the Lorentzian contribution through a common TCH width $H$ and mixing $\eta$:

$$\Omega=(1-\eta)\Omega_G+\eta\Omega_L.$$

Both terms use that combined width: $\sigma=H/\sqrt{8\ln2}$ in $\Omega_G$ and FWHM $H$ in $\Omega_L$.

$$\Omega_L=-\frac{2N}{\pi}\left(\operatorname{Im}[e^pE_1(p)]+\operatorname{Im}[e^qE_1(q)]\right),$$

$$p=\alpha\delta+i\alpha H/2,\qquad q=-\beta\delta+i\beta H/2.$$

$E_1$ is the exponential integral. At zero Lorentzian width the profile reduces to its Gaussian Jorgensen limit; assigning a different width to each mixed kernel would define a different model.

## Ikeda–Carpenter {#ikeda-carpenter}

`tof_ikeda_carpenter` is FullProf's `Npr 13`: the moderator pulse of Ikeda and Carpenter convolved with the pseudo-Voigt of [Jorgensen–Von Dreele](#eq-jorgensen-von-dreele), with the same widths and mixing. The pulse rates depend on the wavelength $\lambda=2d\sin\theta_{\mathrm{bank}}$:

$$\alpha=\frac{1}{\alpha_0+\lambda\alpha_1},\qquad \beta=\frac{1}{\beta_0},\qquad R=\exp\!\left(-\frac{81.799}{\kappa\lambda^2}\right).$$

Here $\alpha_0$ and $\beta_0$ are in µs and $\alpha_1$ in µs/Å, times rather than the rates Jorgensen uses, and $\kappa$ (`storage_kappa`, in meV, the unit of the neutron energy $81.799/\lambda^2$) sets the fraction $R$ of neutrons held in the moderator. With $k=0.05$ the slowing-down part becomes three exponentials, so the profile is a sum over four rates $a\in\{\alpha(1-k),\alpha(1+k),\alpha,\beta\}$ with weights $N_a$ that depend on $R$:

$$\Omega=N\sum_a N_a\big[(1-\eta)\,e^{v_a}\operatorname{erfc}(y_a)-\eta\,\tfrac{2}{\pi}\operatorname{Im}[e^{z_a}E_1(z_a)]\big],\qquad N=\frac{\alpha(1-k^2)}{4k^2},$$

$$v_a=\tfrac12 a(a\sigma^2-2\delta),\qquad y_a=\frac{a\sigma^2-\delta}{\sqrt2\,\sigma},\qquad z_a=-a\delta+\tfrac{i}{2}aH.$$

As $\kappa\to0$ the storage term vanishes and the profile is the bare slowing-down pulse convolved with the pseudo-Voigt.

## References

1. Von Dreele, R. B., Jorgensen, J. D. & Windsor, C. G. (1982). **Journal of Applied Crystallography**, 15, 581–589. Time-of-flight profile modelling.
2. Thompson, P., Cox, D. E. & Hastings, J. B. (1987). **Journal of Applied Crystallography**, 20, 79–83. [DOI](https://doi.org/10.1107/S0021889887087090). Width and mixing convention.
3. Ikeda, S. & Carpenter, J. M. (1985). **Nuclear Instruments and Methods in Physics Research A**, 239, 536–544. [DOI](https://doi.org/10.1016/0168-9002(85)90033-9). Moderator pulse shape.
