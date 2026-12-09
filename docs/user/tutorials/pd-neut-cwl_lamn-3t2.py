"""Size and strain fit: LaMnO₃, 3T2."""
# %% [markdown]
# # Size and strain fit: LaMnO₃, 3T2
#
# Peaks are wider than the instrument makes them when the crystallites are small or strained.
# Size broadening is the same for every order of a reflection; strain broadening grows with it.
# Either can also depend on the direction of the reflection. This tutorial fits LaMnO₃ (Pbnm)
# measured on 3T2 at LLB three ways: with isotropic size and strain, then with Stephens'
# anisotropic strain, then with a crystallite shape, and reads the sizes each reflection sees.
#
# The project is FullProf's `lamn_str` example, started at FullProf's own refined values. It is
# the catalogue case `pd-neut-cwl_lamn-3t2`: the same project the command line fits and the
# app's Examples open. In the app, lesson 3.14 walks through the same fit. The guide
# Crystallite size and strain describes every model.

# %% [markdown]
# ## Import the library

# %%
import easydiffraction as edi

# %% [markdown]
# ## Load the project
#
# Download the project from EasyDiffraction's collection and open it.

# %%
project_path = edi.download_data('pd-neut-cwl_lamn-3t2', destination='data')
project = edi.Project.load(project_path)
experiment = project.experiments['pattern']
broadening = experiment.microstructure['LaMnO3']

# %% [markdown]
# Each phase linked to an experiment has its own size and strain. Here the size model is
# Isotropic, holding the Lorentzian size that FullProf calls Y, and the strain model is Stephens,
# with the one coefficient FullProf fits, S040.

# %%
print('size model:', broadening.size_model, '· strain model:', broadening.strain_model)
project.display.pattern('pattern')

# %% [markdown]
# ## Isotropic size and strain
#
# Start from the simplest model: the same strain along every direction. Choosing the Isotropic
# strain model drops the Stephens coefficients; its Lorentzian strain term is then fitted with
# the Lorentzian size.

# %%
broadening.strain_model = 'isotropic'
broadening.strain_lorentz.free = True

# %%
result = project.analysis.fit()
project.display.fit.results()
project.display.pattern('pattern')
print(f'reduced χ² {result.reduced_chi_square:.2f}, Rwp {result.rwp:.2%}')
print(broadening.size_lorentz)
print(broadening.strain_lorentz)

# %% [markdown]
# Reduced χ² rises from 2.48 to 2.54, and the Lorentzian strain comes out negative, about
# -0.019(9)°: one strain for every direction does not describe this sample.
#
# ## Anisotropic strain
#
# Stephens' model gives each direction its own strain, through one coefficient per term the
# orthorhombic Laue class keeps (S400, S040, S004, S220, S202 and S022). An isotropic term must be
# 0 and fixed before another model of its kind is chosen, so no width is dropped unseen.

# %%
broadening.strain_lorentz = 0
broadening.strain_lorentz.free = False
broadening.strain_model = 'stephens'
for coefficient in experiment.microstructure_strain_coefficients:
    print(coefficient.basis_label, coefficient.value.value)

# %% [markdown]
# Free S040, as FullProf does, and fit again.

# %%
for coefficient in experiment.microstructure_strain_coefficients:
    coefficient.value.free = coefficient.basis_label == 'S040'

# %%
result = project.analysis.fit()
project.display.fit.results()
project.display.pattern('pattern')
print(f'reduced χ² {result.reduced_chi_square:.2f}, Rwp {result.rwp:.2%}')
for coefficient in experiment.microstructure_strain_coefficients:
    print(coefficient.basis_label, coefficient.value)

# %% [markdown]
# Reduced χ² is back at 2.48, and S040 at about 1630, FullProf's value in edi's units: the
# strain is along b.
#
# ## A crystallite shape
#
# The size can come from a shape instead: here an ellipsoid whose three lengths, along a, b and
# c, are fitted. As with strain, the isotropic size term is set to 0 and fixed before the model
# changes. A new shape starts from 50, 80 and 120 nm.

# %%
broadening.size_lorentz = 0
broadening.size_lorentz.free = False
broadening.size_model = 'shape'
shape = experiment.microstructure_shape['LaMnO3']
shape.shape = 'ellipsoid'
shape.length_1 = 50
shape.length_2 = 80
shape.length_3 = 120
for length in (shape.length_1, shape.length_2, shape.length_3):
    length.free = True

# %%
result = project.analysis.fit()
project.display.fit.results()
project.display.pattern('pattern')
print(f'reduced χ² {result.reduced_chi_square:.2f}, Rwp {result.rwp:.2%}')

# %%
print(shape.length_1)
print(shape.length_2)
print(shape.length_3)
for coefficient in experiment.microstructure_strain_coefficients:
    print(coefficient.basis_label, coefficient.value)

# %% [markdown]
# Reduced χ² drops to 2.34. The crystallite comes out about 155, 80 and 122 nm long, shortest
# along b, and S040 falls to about 0 with an s.u. near 300: a crystallite short along b widens
# the 0k0 peaks as the strain did, and these data cannot tell the two apart. Fix one of them, or
# take the one that keeps reduced χ² lower, and say which in the results.
#
# The crystallite's volume, its equivalent-sphere diameter and its sizes along each axis:

# %%
for name, (value, uncertainty) in experiment.crystallite('LaMnO3').items():
    print(name, value, uncertainty)

# %% [markdown]
# ## Sizes per reflection
#
# Each reflection sees the crystallite along its own direction: LVol and LArea are its
# volume-weighted and area-weighted sizes in nm, and the strain is its apparent strain in 10⁻⁶.

# %%
sizes = experiment.apparent_sizes('LaMnO3')
for i in range(8):
    hkl = f'{sizes["index_h"][i]} {sizes["index_k"][i]} {sizes["index_l"][i]}'
    print(
        f'{hkl:>8}  d {sizes["d_spacing"][i]:.3f} Å  LVol {sizes["size_lvol"][i]:.1f} nm  '
        f'LArea {sizes["size_larea"][i]:.1f} nm  strain {sizes["strain"][i]:.0f}'
    )
