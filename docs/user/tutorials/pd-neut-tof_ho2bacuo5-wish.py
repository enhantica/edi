"""Symmetry-mode fit: Ho₂BaCuO₅, WISH, four banks."""
# %% [markdown]
# # Symmetry-mode fit: Ho₂BaCuO₅, WISH, four banks
#
# Fit Ho₂BaCuO₅ at 1.5 K to time-of-flight neutron powder data from WISH at ISIS, four detector
# bank pairs at once. The structure is described by the displacive symmetry modes of its parent
# group Pnma, and the magnetic order by magnetic modes, so the fit refines mode amplitudes instead
# of coordinates and moments. Ho₂O₃ is a small second phase.
#
# The project comes from the FullProf Suite examples by J. Rodríguez-Carvajal (ILL). It starts
# at FullProf's refined values and reaches the full set of 248 free parameters in two stages.
# The case's PROVENANCE.md lists FullProf's amplitudes.
#
# It opens the catalogue case `pd-neut-tof_ho2bacuo5-wish`: the same project the command line fits
# and the app's Examples open.

# %% [markdown]
# ## Import the library

# %%
import easydiffraction as edi

# %% [markdown]
# ## Load the project
#
# Download the project from EasyDiffraction's collection and load it. It holds the two structures,
# one WISH experiment with four bank datasets, and the joint fitting mode.

# %%
project_path = edi.download_data('pd-neut-tof_ho2bacuo5-wish', destination='data')
project = edi.Project.load(project_path)

# %%
print(project.analysis.fitting_mode)

# %% [markdown]
# ## Inspect the structures
#
# Ho₂BaCuO₅ carries the symmetry modes. Its atom coordinates follow the displacive mode
# amplitudes, and its moments follow the magnetic mode amplitudes, in the magnetic space group
# P2₁'/c.

# %%
project.display.structure('Ho2BaCuO5')

# %%
project.display.structure('Ho2O3')

# %% [markdown]
# ## Inspect the WISH banks
#
# Each bank pair is a dataset of WISH, with its own calibration, peak profile,
# background, excluded regions, extinction and special reflections.

# %%
wish = project.experiments['wish']
print([bank.name for bank in wish.datasets])

# %%
project.display.pattern('wish_5_6')

# %%
project.display.pattern('wish_4_7')

# %%
project.display.pattern('wish_3_8')

# %%
project.display.pattern('wish_2_9')

# %% [markdown]
# ## Perform the analysis
#
# Each stage fits all four banks together. First adjust the bank and nuclear parameters with
# the magnetic amplitudes held at their starting values. Then let the magnetic order refine too.

# %% [markdown]
# ### Bank and nuclear parameters
#
# Keep the loaded free flags for the scales, extinction, special reflections, peak shape,
# background and nuclear structure, including the displacive modes. Save the list of magnetic
# amplitudes that FullProf marked free before holding them for this stage. These are the mode
# values in Bohr magnetons (μB).

# %%
structure = project.structures['Ho2BaCuO5']
magnetic_amplitudes = [
    parameter
    for parameter in structure.parameters
    if parameter.free and parameter.name == 'value' and parameter.units == 'bohr_magnetons'
]
for amplitude in magnetic_amplitudes:
    amplitude.free = False

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('wish_5_6')

# %% [markdown]
# ### Magnetic mode amplitudes
#
# Release the held amplitudes and fit again. Modes 7, 10, 11 and 12 stay fixed at zero, as in
# FullProf.

# %%
for amplitude in magnetic_amplitudes:
    amplitude.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %% [markdown]
# Compare the fitted amplitudes with the reference values in PROVENANCE.md. For example,
# FullProf's second mY1 amplitude is 14.21 ± 0.85 μB in EasyDiffraction's convention.

# %%
project.display.structure('Ho2BaCuO5')

# %%
project.display.pattern('wish_5_6')

# %%
project.display.pattern('wish_4_7')

# %%
project.display.pattern('wish_3_8')

# %%
project.display.pattern('wish_2_9')

# %% [markdown]
# ## Report
#
# The HTML report draws the measured, calculated and difference patterns with the reflection
# positions, and lists the structures, the experiments and the fit. Open it in a browser.

# %%
project.report.save_html('pd-neut-tof_ho2bacuo5-wish.html')

# %% [markdown]
# ## Save the project

# %%
project.save_as('pd-neut-tof_ho2bacuo5-wish')
