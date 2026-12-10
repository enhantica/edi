"""Single-crystal fit: taurine, SENJU."""
# %% [markdown]
# # Single-crystal fit: taurine, SENJU
#
# Fit the amino-sulfonic acid taurine to six time-of-flight neutron single-crystal datasets from
# SENJU at J-PARC together, each reflection measured at its own wavelength.
#
# It opens the catalogue case `sc-neut-tof_taurine-senju`: the same project the
# command line fits and the app's Examples open. Banks 2 to 6 share bank 1's three extinction
# terms.

# %% [markdown]
# ## Import the library

# %%
import easydiffraction as edi

# %% [markdown]
# ## Load the project
#
# Open the catalogue project and identify the banks inside its one experiment.
#
# SENJU holds six bank datasets. Bank 1's three extinction coefficients are shared
# across all six banks, which keep their own scales and reflection data.

# %%
project_path = edi.download_data('sc-neut-tof_taurine-senju', destination='data')
project = edi.Project.load(project_path)

structure = project.structures['taurine']
senju = project.experiments['senju']
senju_1, *_ = senju.datasets

# %%
project.display.structure('taurine')
project.display.pattern('senju_1')

# %% [markdown]
# Start with the loaded values and hold the free parameters. Release them in stages below.

# %%
for parameter in project.free_parameters:
    parameter.free = False

# %% [markdown]
# ## Perform the analysis
#
# The fit follows diffraction-lib's change of model for this case: isotropic displacements first,
# then anisotropic tensors. diffraction-lib does not fit the positions, which this case does, so
# they get a stage of their own.

# %% [markdown]
# ### Scales, every site isotropic
#
# Each bank's scale, with every site's displacement isotropic for now.

# %%
for site in structure.atom_sites:
    site.adp_type = 'Biso'
for bank in senju.datasets:
    bank.linked_structures['taurine'].scale.free = True

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('senju_1')

# %% [markdown]
# ### Isotropic displacements
#
# Every site's isotropic displacement.

# %%
for site in structure.atom_sites:
    site.adp_iso.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('senju_1')

# %% [markdown]
# ### Extinction
#
# Bank 1's three extinction terms, which the other banks share.

# %%
senju_1.extinction.coefficient_11.free = True
senju_1.extinction.coefficient_22.free = True
senju_1.extinction.coefficient_33.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('senju_1')

# %% [markdown]
# ### Positions
#
# All fourteen sites' coordinates.

# %%
for site in structure.atom_sites:
    site.fract_x.free = True
    site.fract_y.free = True
    site.fract_z.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('senju_1')

# %% [markdown]
# ### Anisotropic displacements
#
# Back to anisotropic displacements (edi converts the values), with every tensor component free.

# %%
for site in structure.atom_sites:
    site.adp_type = 'beta'
for tensor in structure.atom_site_aniso:
    tensor.adp_11.free = True
    tensor.adp_22.free = True
    tensor.adp_33.free = True
    tensor.adp_12.free = True
    tensor.adp_13.free = True
    tensor.adp_23.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('senju_1')

# %%
project.display.fit.correlations()

# %%
project.display.structure('taurine')

# %% [markdown]
# ## Report
#
# The HTML report draws the measured, calculated and difference patterns with the reflection
# positions, and lists the structures, the experiments and the fit. Open it in a browser.

# %%
project.report.save_html('sc-neut-tof_taurine-senju.html')

# %% [markdown]
# ## Save the project

# %%
project.save_as('sc-neut-tof_taurine-senju')
