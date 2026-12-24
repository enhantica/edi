"""A sample with an instrument file: CeO2 size-strain round robin, laboratory X-ray."""
# %% [markdown]
# # A sample with an instrument file: CeO₂ size-strain round robin, laboratory X-ray
#
# A user is given the instrument file of the diffractometer and never fits the standard: the file
# sets the instrument, fixed, and only the sample's own terms are fitted. This tutorial starts
# from `lemans.irf`, the file the first part,
# [pd-xray-cwl_ceo2-round-robin](pd-xray-cwl_ceo2-round-robin.ipynb), exports. It runs on its own:
# the collection holds that file with this case's entries, as
# `pd-xray-cwl_ceo2-round-robin_sample-lemans`.
#
# The sample is the nanocrystalline CeO₂ of the size-strain round robin (D. Balzar et al.,
# J. Appl. Cryst. 37, 911 (2004)), measured in Le Mans with the Cu K-alpha doublet. Its small
# crystallites broaden its lines.
#
# The command-line example of the same name
# goes one step further: it also fits the displacements and a surface roughness. Here the
# displacements stay fixed and there is no roughness, so the reduced χ² is higher.

# %% [markdown]
# ## Import the library

# %%
import math
import shutil

import easydiffraction as edi

# %% [markdown]
# ## Get the instrument file

# %%
# The collection's copy of lemans.irf, kept under the name the first part saves.
irf = shutil.copy(
    edi.download_data('pd-xray-cwl_ceo2-round-robin_sample-lemans', destination='data'),
    'lemans.irf',
)

# %% [markdown]
# ## Define the project and the structure
#
# The sample's preliminary structure: CeO₂ in Fm-3m, Ce on 4a and O on 8c.

# %%
project = edi.Project(name='pd-xray-cwl_ceo2-round-robin_sample')
path = edi.download_data('pd-xray-cwl_ceo2-round-robin_sample-broadened', destination='data')
project.structures.add_from_edi_path(path)
broadened = project.structures['broadened']

# %% [markdown]
# ## Define the experiment
#
# A new experiment takes the instrument file before its first observations. The instrument
# arrives fixed.

# %%
sample = edi.ExperimentFactory.from_scratch(
    name='sample',
    sample_form='powder',
    beam_mode='constant wavelength',
    radiation_probe='xray',
)
sample.load_instrument_file(irf)
path = edi.download_data('pd-xray-cwl_ceo2-round-robin_sample-sample-data', destination='data')
sample.data = edi.ExperimentFactory.from_data_path(
    name='observations',
    data_path=path,
    beam_mode='constant wavelength',
    radiation_probe='xray',
).data
sample.linked_structures.create(structure_id='broadened', scale=1)
sample.peak_profile.cutoff_widths = 30
sample.background.type = 'chebyshev'
sample.background_x_min = 20
sample.background_x_max = 150
terms = []
for order in range(6):
    term = edi.PolynomialTerm()
    term.order = order
    term.coef = 100.0 if order == 0 else 0.0
    terms.append(term)
sample.background_terms = terms
project.experiments.add(sample)
print(sample.instrument_file)

# %% [markdown]
# ## Fit the sample's scale, zero, cell and background
#
# Everything the instrument file set stays fixed. The file holds no zero, as each mounting has its
# own, so the zero is the sample's to fit. The size terms start at a guess, Size L 0.1° and Size G
# 0.03°², fixed until the next stage: the standard's widths alone are narrower than these lines.

# %%
sample.microstructure.create(structure_id='broadened')
size = sample.microstructure['broadened']
size.size_model = 'isotropic'
size.size_lorentz = 0.1
size.size_gauss = 0.03
for parameter in project.free_parameters:
    parameter.free = False
for parameter in [
    sample.linked_structures['broadened'].scale,
    sample.instrument.calib_twotheta_offset,
    broadened.cell.length_a,
    *[term.coef for term in sample.background_terms],
]:
    parameter.free = True

# %
project.analysis.fit()
project.display.fit.results()

# %
project.display.pattern('sample')

# %% [markdown]
# ## Fit the crystallite size
#
# Size L is the Lorentzian width the crystallite size adds and Size G its Gaussian width, squared.
# The strain stays the standard's, part of the instrument, as in the round robin's model: freed on
# these data, a strain term goes negative.

# %%
size.size_lorentz.free = True
size.size_gauss.free = True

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
# The HTML report draws the measured, calculated and difference patterns. Open it in a browser.

# %%
project.report.save_html('pd-xray-cwl_ceo2-round-robin_sample.html')
project.save_as('pd-xray-cwl_ceo2-round-robin_sample')
