"""Instrument from a standard: CeO2 size-strain round robin, laboratory X-ray."""
# %% [markdown]
# # Instrument from a standard: CeO₂ size-strain round robin, laboratory X-ray
#
# A peak's width has two causes: the instrument and the sample. An instrument scientist fits the
# instrument once per configuration on a standard whose lines are as narrow as the instrument
# allows, and gives the users the result as an instrument file. This tutorial is that first part.
# Its second part, a user fitting a sample with the file, is
# [pd-xray-cwl_ceo2-round-robin_sample](pd-xray-cwl_ceo2-round-robin_sample.ipynb).
#
# The data are the CeO₂ size-strain round robin (D. Balzar et al., J. Appl. Cryst. 37, 911 (2004))
# measured in Le Mans with the Cu K-alpha doublet. The standard is its annealed powder.
#
# It builds the catalogue case `pd-xray-cwl_ceo2-round-robin` step by step: the same project the
# command line fits and the app's Examples open.

# %% [markdown]
# ## Import the library

# %%
from pathlib import Path

import easydiffraction as edi

# %% [markdown]
# ## Define the project

# %%
project = edi.Project(name='pd-xray-cwl_ceo2-round-robin')

# %% [markdown]
# ## Define the structure
#
# CeO₂ in Fm-3m, Ce on 4a and O on 8c. A standard's cell is known, so it is fixed, never fitted.
# With a certified standard, fix the value on its certificate: for NIST SRM 674b ceria,
# a = 5.41153 (30) Å (certificate, Table 3). The round robin's annealed ceria is not a certified
# standard, and its paper gives only a ≈ 5.41 Å, so this tutorial assumes the SRM 674b value for
# it, an approximation.

# %%
path = edi.download_data('pd-xray-cwl_ceo2-round-robin-annealed', destination='data')
project.structures.add_from_edi_path(path)
annealed = project.structures['annealed']
annealed.calc_method = 'le_bail'
print(annealed.cell.length_a.value, annealed.cell.length_a.free)

# %% [markdown]
# ## Define the experiment
#
# The measured standard, with the Le Mans setup: the two wavelengths, their ratio and the
# monochromator.

# %%
path = edi.download_data('pd-xray-cwl_ceo2-round-robin-standard', destination='data')
project.experiments.add_from_edi_path(path)
standard = project.experiments['standard']

# %% [markdown]
# ## Fit the background and the angle calibration
#
# With the wavelengths known and the cell fixed, the zero shift and the sample displacement carry
# the angle calibration. At a synchrotron or a constant-wavelength neutron source, fit the
# wavelength against the fixed cell instead. The reflections' intensities are extracted (Le Bail),
# so the fit is of the instrument alone.

# %%
for parameter in project.free_parameters:
    parameter.free = False
for parameter in [
    standard.instrument.calib_twotheta_offset,
    standard.instrument.calib_sample_displacement,
    *[term.coef for term in standard.background_terms],
]:
    parameter.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('standard')

# %% [markdown]
# ## Fit the instrument's widths and asymmetry
#
# Free the widths U, V, W, X and Y and the asymmetry S/L, tie D/L to it and fit again. The profile
# is the same with S/L and D/L exchanged, so a fit of both could not tell them apart.

# %%
for parameter in [
    standard.instrument_profile.broad_gauss_u,
    standard.instrument_profile.broad_gauss_v,
    standard.instrument_profile.broad_gauss_w,
    standard.instrument_profile.broad_lorentz_x,
    standard.instrument_profile.broad_lorentz_y,
    standard.instrument_profile.asym_fcj_sl,
]:
    parameter.free = True

profile = standard.instrument_profile
project.analysis.aliases.create(id='asym_sl', param=profile.asym_fcj_sl)
project.analysis.aliases.create(id='asym_dl', param=profile.asym_fcj_dl)
project.analysis.constraints.create(id='1', expression='asym_dl = asym_sl')

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %% [markdown]
# ## Check the fit
#
# Export the instrument only from a good fit: the residual stays flat across the whole range, with
# no wave at the peaks that a wrong zero, width or asymmetry would leave.

# %%
project.display.pattern('standard')

# %% [markdown]
# ## Export the instrument file
#
# The file holds the fitted widths and asymmetry, the wavelengths and the monochromator. The zero
# shift and the displacement stay out of it: FullProf keeps them with each sample.

# %%
standard.save_instrument_file('lemans.irf')
print(Path('lemans.irf').read_text(encoding='utf-8'))

# %% [markdown]
# ## Save the project

# %%
project.save_as('pd-xray-cwl_ceo2-round-robin')
