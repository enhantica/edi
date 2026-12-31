"""Instrument and sample: CeO2 size-strain round robin, laboratory X-ray."""
# %% [markdown]
# # Instrument and sample: CeO₂ size-strain round robin, laboratory X-ray
#
# A peak's width has two causes: the instrument and the sample. An instrument scientist fits the
# instrument once per configuration on a standard whose lines are as narrow as the instrument
# allows, and gives the users the result as an instrument file. A user loads that file, fixed, and
# fits only the sample's own terms. This tutorial does both, in one project.
#
# The data are the CeO₂ size-strain round robin (D. Balzar et al., J. Appl. Cryst. 37, 911 (2004))
# measured in Le Mans with the Cu K-alpha doublet. The standard is its annealed powder, the sample
# its nanocrystalline one, whose small crystallites broaden its lines.
#
# It builds the catalogue case `pd-xray-cwl_ceo2-round-robin` step by step: the same project the
# command line fits and the app's Examples open.

# %% [markdown]
# ## Import the library

# %%
import math
from pathlib import Path

import easydiffraction as edi

# %% [markdown]
# ## Define the project

# %%
project = edi.Project(name='pd-xray-cwl_ceo2-round-robin')

# %% [markdown]
# ## Define the standard's structure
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
# ## Define the standard's experiment
#
# The measured standard, with the Le Mans setup: the two wavelengths, their ratio and the
# monochromator.

# %%
path = edi.download_data('pd-xray-cwl_ceo2-round-robin-standard', destination='data')
project.experiments.add_from_edi_path(path)
standard = project.experiments['standard']

# %% [markdown]
# ## Fit the standard's background and angle calibration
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
# ## Check the standard's fit
#
# Export the instrument only from a good fit: the residual stays flat across the whole range, with
# no wave at the peaks that a wrong zero, width or asymmetry would leave.
#
# The fit may note that the Gaussian peak width is near 0. This holds only for the last peaks, near
# 140°, where the Lorentzian width is about 15 times larger. At lower angles both widths are fitted
# well, so the calibration can be used over the measured range.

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
# ## Add the sample
#
# The sample's preliminary structure: CeO₂ in Fm-3m, Ce on 4a and O on 8c. Its experiment comes
# with the instrument file loaded, and the instrument is fixed. The example's file comes from an
# earlier fit of the standard and differs a little from the one just saved. It stays here, so this
# tutorial ends at the example's values. To use yours, call
# `sample.load_instrument_file('lemans.irf')`.

# %%
path = edi.download_data('pd-xray-cwl_ceo2-round-robin-broadened', destination='data')
project.structures.add_from_edi_path(path)
broadened = project.structures['broadened']
path = edi.download_data('pd-xray-cwl_ceo2-round-robin-sample', destination='data')
project.experiments.add_from_edi_path(path)
sample = project.experiments['sample']
print(sample.instrument_file)

# %% [markdown]
# ## Fit each experiment on its own
#
# The two patterns are of two powders and share no parameter, so each is fitted alone: the fitting
# mode is independent. One call fits both. The standard is at its minimum already and stays there.

# %%
project.analysis.fitting_mode = 'independent'

# %% [markdown]
# ## Fit the sample's scale, zero, cell and background
#
# The file holds no zero, as each mounting has its own, so the zero is the sample's to fit. The
# size terms start at a guess, Size L 0.1° and Size G 0.03°², fixed until the next stage: the
# standard's widths alone are narrower than these lines. The surface roughness starts at a = 0.1
# and b = 0.05 and stays there until the last stage.

# %%
for parameter in [
    sample.linked_structures['broadened'].scale,
    sample.instrument.calib_twotheta_offset,
    broadened.cell.length_a,
    *[term.coef for term in sample.background_terms],
]:
    parameter.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('sample')

# %% [markdown]
# ## Fit the crystallite size
#
# Size L is the Lorentzian width the crystallite size adds and Size G its Gaussian width, squared.
# The strain stays the standard's, part of the instrument, as in the round robin's model: freed on
# these data, a strain term goes negative.

# %%
size = sample.microstructure['broadened']
size.size_lorentz.free = True
size.size_gauss.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('sample')

# %% [markdown]
# ## Fit the displacements and the surface roughness
#
# The sample is a flat plate in reflection, and its low-angle lines are weaker than the model
# gives. Without a roughness the displacements would take up that loss and go negative. Free the
# two B iso with the two coefficients of the Pitschke model.

# %%
for parameter in [
    broadened.atom_sites['Ce'].adp_iso,
    broadened.atom_sites['O'].adp_iso,
    sample.surface_roughness.pitschke_a,
    sample.surface_roughness.pitschke_b,
]:
    parameter.free = True

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('sample')

# %% [markdown]
# ## The crystallite size
#
# The two widths give the size profile's integral breadth, from which the volume-weighted size
# follows as λ/β (the round robin's equation 18, at cos θ = 1). The round robin found 224 (1) Å
# on this instrument with the standard's strain, between 216 Å and 227 Å on the others.

# %%
wavelength = sample.instrument.setup_wavelength.value
lorentz = math.pi / 2 * size.size_lorentz.value
gauss = math.sqrt(size.size_gauss.value) / 2 * math.sqrt(math.pi / math.log(2))
k = lorentz / (math.sqrt(math.pi) * gauss)
breadth = gauss * math.exp(-k * k) / math.erfc(k)
print(f'volume-weighted size: {wavelength / math.radians(breadth):.0f} Å')

# %% [markdown]
# ## Report and save
#
# The HTML report draws the measured, calculated and difference patterns of both experiments. Open
# it in a browser.

# %%
project.report.save_html('pd-xray-cwl_ceo2-round-robin.html')
project.save_as('pd-xray-cwl_ceo2-round-robin')
