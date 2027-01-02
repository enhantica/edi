# Crystallite size and strain

Small crystallites and microstrain both make peaks wider than the instrument alone. Size broadening does not depend on
the order of a reflection, strain broadening grows with it, and either can depend on the direction of the reflection
when the crystallites are not spheres or the strain is not the same along every axis. edi keeps these terms per phase:
each structure linked to an experiment has its own size and strain, so two phases in one pattern can broaden
differently.

## Isotropic terms

Every linked phase has four isotropic terms: a Gaussian and a Lorentzian size, and a Gaussian and a Lorentzian strain.
The two size terms are the **Isotropic** size model and the two strain terms the **Isotropic** strain model. They are
the same on constant-wavelength and time-of-flight data and start at zero, so a new project fits them from zero like
any other width. Older projects still open with the same widths: terms kept with the peak profile are copied to every
linked phase, terms set beside the model None read as Isotropic, and the earlier one-microstrain strain model becomes
the same two strain terms.

On constant wavelength the Thompson-Cox-Hastings X tan θ and Y / cos θ have the same shape as the Lorentzian strain
and size terms. X and Y stay in **Peak profile** for the instrument's own Lorentzian width, usually from an
instrument file. In an older project they were fitted to the sample, so they open as each linked phase's Lorentzian
strain and size, with their free flags, and X and Y become 0. The pattern and the fit stay the same.

On constant wavelength, a Gaussian term needs a profile with a Gaussian part, and a Lorentzian term one with a
Lorentzian part. A non-zero or free term the chosen profile cannot carry is refused with the reason.

## Anisotropic size

Choose one size model per phase:

| Size model | What it describes |
| --- | --- |
| None | no size broadening |
| Isotropic | a Gaussian and a Lorentzian size term |
| Uniaxial | a platelet or a needle: broadening along or across one axis, beside the isotropic terms (FullProf's size models 1 and -1) |
| Ellipsoid | a size ellipsoid, one coefficient per tensor term the phase's symmetry keeps |
| Crystallite shape | an ellipsoid, a cylinder or a prism, given by its lengths and angles |
| Spherical harmonics | FullProf's size models 15 to 22, one coefficient per harmonic the phase's symmetry keeps |

Only the coefficients the phase's Laue class allows are listed, each by its usual label (K41, S11 and so on), so a
model cannot break the symmetry of the pattern.

A Uniaxial size is a platelet or a needle, which add to the isotropic size along or across the axis (FullProf's size
models 1 and -1), or a spheroid, an ellipsoid of revolution given by its sizes across and along the axis (GSAS-II's
uniaxial size). Choose the form in the Form column and the axis, such as [001] or [111], in the Shape axis column;
in Python, `size_index_h`, `size_index_k` and `size_index_l` set any axis.

An imported Ellipsoid keeps the frame its program writes it in, so it gives that program's pattern: FullProf's quadratic
form (`Str=2`) is linear in h, k and l squared ("Quadratic form in hkl"), and a GSAS-II ellipsoid is written along the
direct axes ("Direct-axes frame"). The project file writes that frame (`size_ellipsoid_form`), and the app shows it
read-only in the Form column. It is never a choice: picking a size model gives it the Cartesian frame.

## Anisotropic strain

| Strain model | What it describes |
| --- | --- |
| None | no strain broadening |
| Isotropic | a Gaussian and a Lorentzian strain term |
| Stephens | Stephens' quartic form, one coefficient per term the Laue class keeps |

## Units of the coefficients

A coefficient is a plain number in the unit written beside it:

| Coefficient | Unit | What it is |
| --- | --- | --- |
| Stephens S₄₀₀, S₀₄₀ and so on | Å⁻⁴ | the sum of the terms times h, k and l to their powers is the square of the full width of 1/d², as in Stephens' paper |
| Platelet, needle and spherical harmonics | Å⁻¹ | the sum is the size part's integral breadth in 1/d |
| Ellipsoid in FullProf's quadratic form | Å⁻³ | the sum times d² is that breadth |
| Spheroid D⊥ and D‖ | µm | one over the full width in 1/d across the axis and along it |
| Ellipsoid S₁₁, S₂₂ and so on | µm⁻² | the inverse square of such a size |

A strain coefficient is a small number, 6.5·10⁻⁹ Å⁻⁴ for the LaMnO₃ below, so files, tables and Python write it with a
power of ten: `6.52e-9(84)`. The apparent strain in the Reflections table is a fraction.

Projects saved before version 27.1 hold FullProf's scaled numbers (S₀₄₀ 1630 for the same strain). They open with the
present ones, their uncertainties, constraints and scan results too, and the fit is the same. After a save, a project
that holds one of these numbers opens only in 27.1 and later. The spheroid's D and the ellipsoid's S₁₁ and so on are
as before.

Each anisotropic model has a mixing parameter that sets how much of its width is Lorentzian; the shape model
sets it from the shape itself.

## In the app

On the Experiment page the **Peak profile** group has the profile function, then **Instrument**, then
**Microstructure**: a table with one row per linked phase, its structure's colour, and its **Size model**, **Form** and
**Strain model**. Form is the shape of a Crystallite shape or the platelet or needle of a Uniaxial; an imported law shows
there read-only, and a model with no form shows "—". The selected row (the first at
the start) is the phase whose numbers show below the table, six to a row: its size fields, then its strain fields from a
new line.

Choosing another model leaves the pattern as it was. A new Ellipsoid or Crystallite shape takes over the phase's
Isotropic size as a sphere with the same widths, and the Isotropic terms go to 0. With no size, an Ellipsoid starts
with all its terms at 0 and a Crystallite shape with lengths shown as ∞, both no size broadening. A new Uniaxial keeps the Isotropic terms and starts its own term at 0. The new parameters start fixed.
Choosing another model while an Isotropic term is non-zero or free, where the new model cannot take it over, is refused
until it is 0 and fixed, so no term is dropped unseen. When a model cannot be calculated, the plot says why.

With **Sizes and strain** ticked in the page's **Settings** tab (Reflection columns), the **Reflections** table adds
each reflection's volume-weighted and area-weighted sizes (LVol, LArea) and its apparent strain after a calculation.

## Fitting

A phase has one size model and one strain model, so an isotropic and an anisotropic term of one kind are never fitted
together. Size needs well-resolved peaks at high angle (or short d on time-of-flight) to be told apart from the
instrument. A fit with a free size warns when none of the phase's reflections lies at high angle in the included
range; the warning does not check that a reflection there is strong or resolved, so its silence is no proof.

The CLI project `docs/user/cli/pd-neut-cwl_lamn-3t2` (LaMnO₃ on 3T2) fits one Stephens coefficient and matches FullProf's refinement of the same model. `docs/user/cli/pd-neut-tof_lamn-pol-str` (LaMnO₃ on
POLARIS) fits three Stephens coefficients on time-of-flight data, also against FullProf's refinement.
Follow [lesson 3.16, Crystallite size and strain](../lessons/index.md) to work through the 3T2 case.

## Importing and exporting

| Program | Read | Written |
| --- | --- | --- |
| FullProf | per-phase isotropic terms, size models 1 and -1 (Uniaxial), 15 to 22, the quadratic form (Ellipsoid), Stephens strain | the same except the quadratic form; Stephens strain on constant wavelength, for the monoclinic, orthorhombic, tetragonal and cubic classes |
| GSAS-II | isotropic size (Isotropic), uniaxial (Uniaxial) and ellipsoidal (Ellipsoid); isotropic and generalized microstrain | — |

A source coefficient that the phase's symmetry does not allow, or one edi cannot yet read (GSAS-II uniaxial
microstrain), is refused with the item named, so nothing is imported in a different meaning. A term the
source refines keeps the same freedom in edi: when the phase's symmetry cannot repeat that freedom, the import is
refused, naming the term.
