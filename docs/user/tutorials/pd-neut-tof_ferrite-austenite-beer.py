"""Joint fit: ferrite and austenite, BEER."""
# %% [markdown]
# # Joint fit: ferrite and austenite, BEER
#
# Calibrate the BEER instrument at ESS with two McStas-simulated banks of a ferrite and austenite
# duplex steel, fitted together: each bank has its own zero and resolution.
#
# It opens the catalogue case `pd-neut-tof_ferrite-austenite-beer`: the same project
# the command line fits and the app's Examples open. Austenite's displacement follows ferrite's,
# and each phase's scale in bank n2 follows bank s2.

# %% [markdown]
# ## Import the library

# %%
import easydiffraction as edi

# %% [markdown]
# ## Load the project
#
# Open the catalogue project and identify the banks inside its one experiment.
#
# BEER holds the S2 and N2 datasets. Each keeps its own calibration, peak profile
# and background. The project shares each phase's scale across the banks and ties the
# phases' iron displacements with an alias and a constraint.

# %%
project_path = edi.download_data('pd-neut-tof_ferrite-austenite-beer', destination='data')
project = edi.Project.load(project_path)

ferrite = project.structures['ferrite']
beer = project.experiments['beer']
bank_n2, bank_s2 = beer.datasets

# %%
project.display.constraints()
project.display.pattern('expt_s2')

# %% [markdown]
# Start with the loaded values and hold the free parameters. Release them in stages below.

# %%
for parameter in project.free_parameters:
    parameter.free = False

# %% [markdown]
# ## Perform the analysis
#
# The cells stay fixed: this is a calibration, and the two phases are the standards.

# %% [markdown]
# ### Scales and time-of-flight calibration
#
# Both phases' scales and each bank's DIFC offset put the peaks in place and at the right height.

# %%
bank_s2.linked_structures['ferrite'].scale.free = True
bank_s2.linked_structures['austenite'].scale.free = True
bank_s2.instrument.calib_d_to_tof_offset.free = True
bank_n2.instrument.calib_d_to_tof_offset.free = True

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('expt_s2')

# %%
project.display.pattern('expt_n2')

# %% [markdown]
# ### Background
#
# Each bank's background points; the last, past the end of the data, stays fixed.

# %%
for point in bank_s2.background:
    point.intensity.free = True
for point in bank_n2.background:
    point.intensity.free = True
bank_s2.background[30].intensity.free = False
bank_n2.background[30].intensity.free = False

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('expt_s2')

# %%
project.display.pattern('expt_n2')

# %% [markdown]
# ### Peak widths
#
# Each bank's widths.

# %%
for parameter in (
    bank_s2.instrument_profile.broad_gauss_sigma_0,
    bank_s2.instrument_profile.broad_gauss_sigma_1,
    bank_s2.instrument_profile.broad_gauss_sigma_2,
    bank_s2.instrument_profile.broad_lorentz_gamma_0,
    bank_n2.instrument_profile.broad_gauss_sigma_0,
    bank_n2.instrument_profile.broad_gauss_sigma_1,
    bank_n2.instrument_profile.broad_gauss_sigma_2,
    bank_n2.instrument_profile.broad_lorentz_gamma_0,
):
    parameter.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('expt_s2')

# %%
project.display.pattern('expt_n2')

# %% [markdown]
# ### Displacement
#
# Last, ferrite's displacement; austenite's follows it.

# %%
ferrite.atom_sites['Fe'].adp_iso.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('expt_s2')

# %%
project.display.pattern('expt_n2')

# %%
project.display.fit.correlations()

# %%
project.display.structure('ferrite')

# %%
project.display.structure('austenite')

# %% [markdown]
# ## Report
#
# The HTML report draws the measured, calculated and difference patterns with the reflection
# positions, and lists the structures, the experiments and the fit. Open it in a browser.

# %%
project.report.save_html('pd-neut-tof_ferrite-austenite-beer.html')

# %% [markdown]
# ## Save the project

# %%
project.save_as('pd-neut-tof_ferrite-austenite-beer')
