"""Instrument from a standard: CeO2 size-strain round robin, laboratory X-ray."""
# %% [markdown]
# # Instrument from a standard: CeO₂ size-strain round robin, laboratory X-ray
#
# A peak's width has two causes: the instrument and the sample. To measure the sample's, fit the
# instrument first on a standard whose lines are as narrow as the instrument allows, save that
# calibration as an instrument file, and load it, locked, for the sample. Only the sample's terms
# are then fitted.
#
# The data are the CeO₂ size-strain round robin (D. Balzar et al., J. Appl. Cryst. 37, 911 (2004))
# measured in Le Mans with the Cu K-alpha doublet: an annealed powder with narrow lines, the
# standard, and a nanocrystalline powder whose small crystallites broaden its lines, the sample.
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
#
# A new project is empty: it holds no structure and no experiment until you add them.

# %%
project = edi.Project(name='pd-xray-cwl_ceo2-round-robin')

# %% [markdown]
# ## Define the structures
#
# Each powder has its own structure, so the two fits share no parameter: the annealed standard
# and the broadened sample. Both are CeO₂ in Fm-3m, Ce on 4a and O on 8c.

# %%
path = edi.download_data('pd-xray-cwl_ceo2-round-robin-annealed', destination='data')
project.structures.add_from_edi_path(path)
path = edi.download_data('pd-xray-cwl_ceo2-round-robin-broadened', destination='data')
project.structures.add_from_edi_path(path)
annealed = project.structures['annealed']
broadened = project.structures['broadened']

# %% [markdown]
# ## Define the experiments
#
# Load both experiments from EasyDiffraction's collection, each with its measured pattern: the
# standard and the sample. Both describe the same diffractometer: the Cu K-alpha 1 and 2
# wavelengths, the graphite monochromator, the TCH pseudo-Voigt profile and a Chebyshev background.

# %%
path = edi.download_data('pd-xray-cwl_ceo2-round-robin-standard', destination='data')
project.experiments.add_from_edi_path(path)
path = edi.download_data('pd-xray-cwl_ceo2-round-robin-sample', destination='data')
project.experiments.add_from_edi_path(path)
standard = project.experiments['standard']
sample = project.experiments['sample']

# %% [markdown]
# Two experiments are fitted jointly. The parameters left fixed decide which one a fit changes.

# %%
project.analysis.fitting_mode = 'joint'

# %%
project.display.pattern('standard')

# %% [markdown]
# ## Calibrate the instrument on the standard
#
# Free the standard's widths U, V, W, X and Y, with its scale, zero, background and cell.

# %%
calibration = [
    standard.peak.broad_gauss_u,
    standard.peak.broad_gauss_v,
    standard.peak.broad_gauss_w,
    standard.peak.broad_lorentz_x,
    standard.peak.broad_lorentz_y,
    standard.linked_structures['annealed'].scale,
    standard.instrument.calib_twotheta_offset,
    annealed.cell.length_a,
    *[term.coef for term in standard.background_terms],
]
for parameter in calibration:
    parameter.free = True

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('standard')

# %% [markdown]
# ## Save the instrument as a file
#
# The fitted widths, the wavelengths and the monochromator are the instrument. Save them as a
# FullProf instrument resolution file.

# %%
standard.save_instrument_file('lemans.irf')
print(Path('lemans.irf').read_text(encoding='utf-8'))

# %% [markdown]
# ## Load the instrument file for the sample
#
# Loading the file gives the sample the standard's instrument, locked: a fit leaves it as the file
# gives it, and it cannot be freed until it is unlocked.

# %%
sample.load_instrument_file('lemans.irf')
print(sample.instrument_file, sample.instrument_locked)

# %% [markdown]
# ## Fit only the sample's terms
#
# Fix the standard's parameters, then free the sample's size terms with its scale, zero,
# background and cell. Size L is the Lorentzian width the crystallite size adds and Size G its
# Gaussian width, squared.

# %%
for parameter in calibration:
    parameter.free = False
for parameter in [
    sample.peak.broad_lorentz_size,
    sample.peak.broad_gauss_size,
    sample.linked_structures['broadened'].scale,
    sample.instrument.calib_twotheta_offset,
    broadened.cell.length_a,
    *[term.coef for term in sample.background_terms],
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
lorentz = math.pi / 2 * sample.peak.broad_lorentz_size.value
gauss = math.sqrt(sample.peak.broad_gauss_size.value) / 2 * math.sqrt(math.pi / math.log(2))
k = lorentz / (math.sqrt(math.pi) * gauss)
breadth = gauss * math.exp(-k * k) / math.erfc(k)
print(f'volume-weighted size: {wavelength / math.radians(breadth):.0f} Å')

# %% [markdown]
# ## Report
#
# The HTML report draws the measured, calculated and difference patterns with the reflection
# positions, and lists the structures, the experiments and the fit. Open it in a browser.

# %%
project.report.save_html('pd-xray-cwl_ceo2-round-robin.html')

# %% [markdown]
# ## Save the project

# %%
project.save_as('pd-xray-cwl_ceo2-round-robin')

# %% [markdown]
# ## The same without a file: the standard's own experiment
#
# A project edi saved needs no instrument file. Load its standard's experiment into a new project,
# give it the sample's measured pattern in place of its own, and lock its instrument: the fit then
# refines only the sample's terms and leaves every instrument value as the standard's fit left it.
# The sample is CeO₂ too, so the standard's structure serves.

# %%
native = edi.Project(name='ceo2-native')
native.structures.add_from_edi_path('pd-xray-cwl_ceo2-round-robin/structures/annealed.edi')
native.experiments.add_from_edi_path('pd-xray-cwl_ceo2-round-robin/experiments/standard.edi')
swapped = native.experiments['standard']
swapped.data = sample.data
swapped.instrument_locked = True
swapped.peak.broad_lorentz_size = 0.1
swapped.peak.broad_gauss_size = 0.03
for parameter in [swapped.peak.broad_lorentz_size, swapped.peak.broad_gauss_size]:
    parameter.free = True

# %%
native.analysis.fit()
native.display.fit.results()

# %% [markdown]
# Unlocking lets a calibration fit vary the instrument parameters again.

# %%
swapped.instrument_locked = False
