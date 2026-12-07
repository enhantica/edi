"""Symmetry-mode fit: Ho₂BaCuO₅, WISH, four banks."""
# %% [markdown]
# # Symmetry-mode fit: Ho₂BaCuO₅, WISH, four banks
#
# Fit Ho₂BaCuO₅ at 1.5 K to time-of-flight neutron powder data from WISH at ISIS, four detector
# bank pairs at once. The structure is described by the displacive symmetry modes of its parent
# group Pnma, and the magnetic order by magnetic modes, so the fit refines mode amplitudes instead
# of coordinates and moments. Ho₂O₃ is a small second phase.
#
# The project is FullProf's own example, opened from its control file. It starts at FullProf's
# refined values with FullProf's 248 free parameters, so the fit shows that edi reaches the same
# minimum. The case's PROVENANCE.md lists FullProf's amplitudes.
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
# the four experiments and the joint fitting mode.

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
# ## Inspect the experiments
#
# Each experiment is one bank pair, named after it, with its own calibration, peak profile,
# background, excluded regions, extinction and special reflections.

# %%
for name in ['wish_5_6', 'wish_4_7', 'wish_3_8', 'wish_2_9']:
    project.display.pattern(name)

# %% [markdown]
# ## Perform the analysis
#
# The free set is FullProf's: per bank the scales, extinction, special reflections, peak shape and
# background, with the displacive and magnetic mode amplitudes. Four magnetic amplitudes stay at
# zero, as FullProf holds them.

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %% [markdown]
# The fit ends after 1 iteration with reduced χ² 5.73 and Rwp 3.16 %. The magnetic amplitudes stay
# within FullProf's uncertainty of its values, for example the second mY1 amplitude near 14.2.

# %%
for name in ['wish_5_6', 'wish_4_7', 'wish_3_8', 'wish_2_9']:
    project.display.pattern(name)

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
