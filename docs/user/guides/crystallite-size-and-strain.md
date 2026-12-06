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
and size terms. X and Y stay in **Peak profile · Instrument** for the instrument's own Lorentzian width, usually from an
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
| Crystallite shape | an ellipsoid, a cylinder or a prism, given by its lengths and angles |
| Spherical harmonics | FullProf's size models 15 to 22, one coefficient per harmonic the phase's symmetry keeps |
| Quadratic form | a quadratic form in h, k, l (FullProf `Str=2`) |
| Ellipsoidal | GSAS-II's isotropic, uniaxial or general size |
| Platelet or needle | FullProf's size models 1 and -1, broadening along or across one axis |

Only the coefficients the phase's Laue class allows are listed, each by its usual label (K41, S400 and so on), so a
model cannot break the symmetry of the pattern.

## Anisotropic strain

| Strain model | What it describes |
| --- | --- |
| None | no strain broadening |
| Isotropic | a Gaussian and a Lorentzian strain term |
| Stephens | Stephens' quartic form, one coefficient per term the Laue class keeps |

Each anisotropic model has a mixing parameter that sets how much of its width is Lorentzian; the shape model
sets it from the shape itself.

## In the app

On the Experiment page the **Peak profile · Microstructure** group follows **Peak profile · Instrument**. With several linked phases a phase
selector at the top picks the one shown. Under it the **Size model**, **Strain model** and **Shape** selectors share one
row, the shape's place left empty unless the size model is **Crystallite shape**. Then come the phase's numbers, six
to a row: the Isotropic terms, a shape's lengths and the angles its Laue class has, or an anisotropic model's mixing,
then the size and strain coefficients by label, so the six Stephens terms fill one row. A new shape starts from three unequal
lengths, so each length the class keeps has its own effect. Choosing another model while an Isotropic term is
non-zero or free is refused until it is 0 and fixed, so no term is dropped unseen.

With **Sizes and strain** ticked in the page's **Settings** tab (Reflection columns), the **Reflections** table adds
each reflection's volume-weighted and area-weighted sizes (LVol, LArea) and its apparent strain after a calculation.

## Fitting

A phase has one size model and one strain model, so an isotropic and an anisotropic term of one kind are never fitted
together. Size needs well-resolved peaks at high angle (or short d on time-of-flight) to be told apart from the
instrument. A fit with a free size warns when none of the phase's reflections lies at high angle in the included
range; the warning does not check that a reflection there is strong or resolved, so its silence is no proof.

The CLI project `docs/user/cli/pd-neut-cwl_lamn-3t2` (LaMnO₃ on 3T2) fits one Stephens coefficient and matches FullProf's refinement of the same model. `docs/user/cli/pd-neut-tof_lamn-pol-str` (LaMnO₃ on
POLARIS) fits three Stephens coefficients on time-of-flight data, also against FullProf's refinement.

## Importing and exporting

| Program | Read | Written |
| --- | --- | --- |
| FullProf | per-phase isotropic terms, size models 1, -1 and 15 to 22, Stephens strain | the same; Stephens strain on constant wavelength, for the monoclinic, orthorhombic, tetragonal and cubic classes |
| GSAS-II | isotropic, uniaxial and ellipsoidal size; isotropic and generalized microstrain | — |

A source coefficient that the phase's symmetry does not allow, or one edi cannot yet read (FullProf's quadratic size and
GSAS-II uniaxial microstrain), is refused with the item named, so nothing is imported in a different meaning. A term the
source refines keeps the same freedom in edi: when the phase's symmetry cannot repeat that freedom, the import is
refused, naming the term.
