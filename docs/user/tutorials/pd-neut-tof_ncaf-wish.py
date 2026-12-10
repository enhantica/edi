"""Joint fit: Na₂Ca₃Al₂F₁₄, WISH."""
# %% [markdown]
# # Joint fit: Na₂Ca₃Al₂F₁₄, WISH
#
# Fit Na₂Ca₃Al₂F₁₄ to time-of-flight neutron powder data from WISH at ISIS, all five detector bank
# pairs at once. Each bank has its own calibration and profile; the structure is shared.
#
# It opens the catalogue case `pd-neut-tof_ncaf-wish`: the same project the command
# line fits and the app's Examples open.

# %% [markdown]
# ## Import the library

# %%
import easydiffraction as edi

# %% [markdown]
# ## Load the project
#
# Open the catalogue project and identify the banks inside its one experiment.
#
# WISH holds five bank-pair datasets. Each keeps its own calibration, peak profile,
# exclusions, scale and background.

# %%
project_path = edi.download_data('pd-neut-tof_ncaf-wish', destination='data')
project = edi.Project.load(project_path)

structure = project.structures['ncaf']
wish = project.experiments['wish']
wish_1_10, wish_2_9, wish_3_8, wish_4_7, wish_5_6 = wish.datasets

# %%
project.display.structure('ncaf')
project.display.pattern('wish_1_10')

# %% [markdown]
# Start with the loaded values and hold the free parameters. Release them in stages below.

# %%
for parameter in project.free_parameters:
    parameter.free = False

# %% [markdown]
# ## Perform the analysis
#
# Five banks fit together. diffraction-lib's tutorial of this case fits two banks at once with
# everything free; this one has five, so it stages them.

# %% [markdown]
# ### Scales and time-of-flight calibration
#
# Each bank's scale and DIFC offset and linear term put its peaks in place and at the right
# height.

# %%
for parameter in (
    wish_1_10.linked_structures['ncaf'].scale,
    wish_2_9.linked_structures['ncaf'].scale,
    wish_3_8.linked_structures['ncaf'].scale,
    wish_4_7.linked_structures['ncaf'].scale,
    wish_5_6.linked_structures['ncaf'].scale,
):
    parameter.free = True
for parameter in (
    wish_1_10.instrument.calib_d_to_tof_offset,
    wish_1_10.instrument.calib_d_to_tof_linear,
    wish_2_9.instrument.calib_d_to_tof_offset,
    wish_2_9.instrument.calib_d_to_tof_linear,
    wish_3_8.instrument.calib_d_to_tof_offset,
    wish_3_8.instrument.calib_d_to_tof_linear,
    wish_4_7.instrument.calib_d_to_tof_offset,
    wish_4_7.instrument.calib_d_to_tof_linear,
    wish_5_6.instrument.calib_d_to_tof_offset,
    wish_5_6.instrument.calib_d_to_tof_linear,
):
    parameter.free = True

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('wish_1_10')

# %%
project.display.pattern('wish_2_9')

# %%
project.display.pattern('wish_3_8')

# %%
project.display.pattern('wish_4_7')

# %%
project.display.pattern('wish_5_6')

# %% [markdown]
# ### Background
#
# Each bank's background points; bank 1-10's first and last stay fixed, as its source has them.

# %%
for point in wish_1_10.background:
    point.intensity.free = True
for point in wish_2_9.background:
    point.intensity.free = True
for point in wish_3_8.background:
    point.intensity.free = True
for point in wish_4_7.background:
    point.intensity.free = True
for point in wish_5_6.background:
    point.intensity.free = True
wish_1_10.background[0].intensity.free = False
wish_1_10.background[35].intensity.free = False

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('wish_1_10')

# %%
project.display.pattern('wish_2_9')

# %%
project.display.pattern('wish_3_8')

# %%
project.display.pattern('wish_4_7')

# %%
project.display.pattern('wish_5_6')

# %% [markdown]
# ### Peak asymmetry
#
# Each bank's back-to-back exponentials, the terms its data determine; bank 1-10 keeps its
# instrument values.

# %%
for parameter in (
    wish_2_9.instrument_profile.rise_alpha_0,
    wish_2_9.instrument_profile.rise_alpha_1,
    wish_2_9.instrument_profile.decay_beta_0,
    wish_2_9.instrument_profile.decay_beta_1,
    wish_3_8.instrument_profile.rise_alpha_0,
    wish_3_8.instrument_profile.rise_alpha_1,
    wish_3_8.instrument_profile.decay_beta_0,
    wish_3_8.instrument_profile.decay_beta_1,
    wish_4_7.instrument_profile.rise_alpha_0,
    wish_4_7.instrument_profile.rise_alpha_1,
    wish_4_7.instrument_profile.decay_beta_0,
    wish_4_7.instrument_profile.decay_beta_1,
    wish_5_6.instrument_profile.rise_alpha_0,
    wish_5_6.instrument_profile.rise_alpha_1,
    wish_5_6.instrument_profile.decay_beta_0,
    wish_5_6.instrument_profile.decay_beta_1,
):
    parameter.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('wish_2_9')

# %% [markdown]
# ### Gaussian widths
#
# The Gaussian width terms the banks' data determine.

# %%
for parameter in (
    wish_2_9.instrument_profile.broad_gauss_sigma_1,
    wish_2_9.instrument_profile.broad_gauss_sigma_2,
    wish_3_8.instrument_profile.broad_gauss_sigma_1,
    wish_3_8.instrument_profile.broad_gauss_sigma_2,
    wish_4_7.instrument_profile.broad_gauss_sigma_1,
    wish_4_7.instrument_profile.broad_gauss_sigma_2,
    wish_5_6.instrument_profile.broad_gauss_sigma_2,
):
    parameter.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('wish_2_9')

# %% [markdown]
# ### Lorentzian width
#
# Bank 2-9's Lorentzian term.

# %%
wish_2_9.instrument_profile.broad_lorentz_gamma_1.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('wish_1_10')

# %%
project.display.pattern('wish_2_9')

# %%
project.display.pattern('wish_3_8')

# %%
project.display.pattern('wish_4_7')

# %%
project.display.pattern('wish_5_6')

# %% [markdown]
# ### Absorption
#
# Banks 2-9 to 5-6 each fit their absorption.

# %%
for parameter in (
    wish_2_9.absorption.abscor1,
    wish_3_8.absorption.abscor1,
    wish_4_7.absorption.abscor1,
    wish_5_6.absorption.abscor1,
):
    parameter.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('wish_1_10')

# %%
project.display.pattern('wish_2_9')

# %%
project.display.pattern('wish_3_8')

# %%
project.display.pattern('wish_4_7')

# %%
project.display.pattern('wish_5_6')

# %% [markdown]
# ### Atom positions
#
# The coordinates the cubic symmetry leaves free.

# %%
for site in structure.atom_sites:
    for coordinate in (site.fract_x, site.fract_y, site.fract_z):
        coordinate.free = not coordinate.symmetry_constrained

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('wish_1_10')

# %%
project.display.pattern('wish_2_9')

# %%
project.display.pattern('wish_3_8')

# %%
project.display.pattern('wish_4_7')

# %%
project.display.pattern('wish_5_6')

# %% [markdown]
# ### Displacements

# %%
for site in structure.atom_sites:
    site.adp_iso.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('wish_1_10')

# %%
project.display.pattern('wish_2_9')

# %%
project.display.pattern('wish_3_8')

# %%
project.display.pattern('wish_4_7')

# %%
project.display.pattern('wish_5_6')

# %%
project.display.fit.correlations()

# %%
project.display.structure('ncaf')

# %% [markdown]
# ## Report
#
# The HTML report draws the measured, calculated and difference patterns with the reflection
# positions, and lists the structures, the experiments and the fit. Open it in a browser.

# %%
project.report.save_html('pd-neut-tof_ncaf-wish.html')

# %% [markdown]
# ## Save the project

# %%
project.save_as('pd-neut-tof_ncaf-wish')
