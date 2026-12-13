"""Magnetic structure with two propagation vectors: CeB₆, D20."""
# %% [markdown]
# # Magnetic structure with two propagation vectors: CeB₆, D20
#
# Fit the magnetic structure of CeB₆ to a constant-wavelength neutron powder pattern from D20 at
# the ILL. The pattern is a difference: the one measured at 0.06 K minus the one at 3.8 K, so the
# nuclear peaks cancel and only the magnetic peaks remain.
#
# CeB₆ orders with two propagation vectors of its cubic cell, k₁ = (¼, ¼, 0) and k₂ = (¼, ¼, ½).
# Together they give a commensurate structure in a cell 4a x 4b x 2c of the cubic one, with the
# magnetic space group P_abam (BNS 55.360). The cerium atoms fall on two orbits, Ce_1 and Ce_2,
# each with its moment along (-1, 1, 0). One symmetry-mode amplitude sets the size on each orbit.
#
# It builds the catalogue case `pd-neut-cwl_ceb6-d20` step by step: the command line fits the same
# project and the app's Examples open it.

# %% [markdown]
# ## Import the library

# %%
import easydiffraction as edi

# %% [markdown]
# ## Define the project
#
# A new project is empty: it holds no structure and no experiment until you add them.

# %%
project = edi.Project(name='pd-neut-cwl_ceb6-d20')

# %% [markdown]
# ## Define the structure
#
# Load the magnetic structure from EasyDiffraction's collection. Its file gives the magnetic
# space group with its operations, the 4a x 4b x 2c cell, the two free mode amplitudes,
# and the Ce³⁺ magnetic form factor. `python -m edi magnetic add --parameters modes` wrote it
# from the cubic parent Pm-3m and the two propagation vectors.

# %%
path = edi.download_data('pd-neut-cwl_ceb6-d20-ceb6_55_360', destination='data')
project.structures.add_from_cif_path(path)
structure = project.structures['ceb6_55_360']

# %%
print(
    'Magnetic group:',
    structure.space_group_magn['name_bns'],
    structure.space_group_magn['number_bns'],
)
print('Ce_1', structure.atom_site_moment['Ce_1'].symmform)
print('Ce_2', structure.atom_site_moment['Ce_2'].symmform)

# %%
project.display.structure('ceb6_55_360')

# %% [markdown]
# ## Define the experiment
#
# Create the experiment from the difference pattern in EasyDiffraction's collection, then describe
# the instrument, the peak profile, the absorption, the background and the excluded regions. They
# are the values of FullProf's own fit of these data (the case's PROVENANCE.md).
#
# The profile is a pseudo-Voigt with Bérar-Baldinozzi asymmetry. Its mixing η starts at 0.3 and is
# fitted; the widths and the asymmetry are the instrument's and stay fixed.

# %%
data_path = edi.download_data('pd-neut-cwl_ceb6-d20-d20-data', destination='data')
project.experiments.add_from_data_path(
    name='d20',
    data_path=data_path,
    sample_form='powder',
    beam_mode='constant wavelength',
    radiation_probe='neutron',
    scattering_type='bragg',
)
experiment = project.experiments['d20']
experiment.instrument.name = 'D20'
experiment.instrument.facility = 'ILL'
experiment.instrument.setup_wavelength = 2.4209
experiment.instrument.calib_twotheta_offset = 0.24656
experiment.peak_profile.function = 'cwl_pseudo_voigt_berar_baldinozzi'
experiment.peak_profile.cutoff_widths = 6
experiment.instrument_profile.broad_gauss_u = 6.598657
experiment.instrument_profile.broad_gauss_v = -4.804136
experiment.instrument_profile.broad_gauss_w = 1.017206
experiment.peak_profile.mixing_eta_0 = 0.3
experiment.peak_profile.mixing_eta_1 = 0
experiment.instrument_profile.asym_bb_a0 = -0.20425
experiment.instrument_profile.asym_bb_b0 = -0.02564
experiment.instrument_profile.asym_bb_a1 = 0
experiment.instrument_profile.asym_bb_b1 = 0
experiment.instrument_profile.asym_bb_limit = 80
experiment.absorption.type = 'cylinder-lobanov'
experiment.absorption.mu_r = 0.581

# %% [markdown]
# The background is a line through 17 points. The excluded regions leave out the angles below 6°,
# the three regions around the nuclear peaks (100), (110) and (111) of CeB₆, near 34°, 49° and 61°,
# and everything above 64°.

# %%
background = [
    (1.01, 5.356),
    (10.454, 4.98),
    (14.721, 4.854),
    (19.509, 5.043),
    (22.423, 5.147),
    (28.668, 5.147),
    (38.034, 5.273),
    (46.152, 5.879),
    (50.003, 5.963),
    (52.293, 5.921),
    (55.415, 5.775),
    (69.153, 5.607),
    (79.664, 5.775),
    (98.203, 5.756),
    (108.797, 5.944),
    (128.988, 5.85),
    (154.57, 5.944),
]
for position, intensity in background:
    experiment.background.create(position=position, intensity=intensity)
for start, end in ((0, 6), (33.5, 35), (48.5, 50), (60.3, 62), (64, 180)):
    experiment.excluded_regions.create(start=start, end=end)

# %% [markdown]
# ### The scale
#
# In a pattern of magnetic peaks only, the scale and the size of the moments change the
# intensities in the same way, so they cannot both be fitted. The scale is fixed at FullProf's,
# 32.501, divided by 32²: edi scales per magnetic cell and FullProf per cubic cell, and the
# magnetic cell holds 32 cubic cells. The moments then come out in Bohr magnetons.

# %%
experiment.linked_structures.create(structure_id='ceb6_55_360', scale=32.501 / 32**2)

# %%
project.display.pattern('d20')

# %% [markdown]
# ## Perform the analysis
#
# ### Mode amplitudes
#
# A structure from the collection arrives with nothing free, so free its two mode amplitudes.
# Each gives the moment on one Ce orbit, with Mx = -My and Mz = 0. Fit the amplitudes with the
# profile held.

# %%
for parameter in structure.parameters:
    if (parameter.name, parameter.units) == ('value', 'bohr_magnetons'):
        parameter.free = True
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# ### Peak mixing
#
# Free the pseudo-Voigt mixing η and refine it alongside the two amplitudes.

# %%
experiment.peak_profile.mixing_eta_0.free = True

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# The fit ends near reduced χ² 2.39 and Rwp 3.95 %, with My about 0.38 μB on Ce_1 and 0.30 μB on
# Ce_2 and η about 0.36. FullProf, fitting the same data with the same profile as four Fourier
# waves, gives 0.383(4) and 0.302(4) μB, η 0.360(57), χ² 2.41 and Rwp 3.97 %.

# %%
project.display.fit.correlations()

# %%
project.display.structure('ceb6_55_360')

# %% [markdown]
# ## Report
#
# The HTML report draws the measured, calculated and difference patterns with the reflection
# positions, and lists the structures, the experiments and the fit. Open it in a browser.

# %%
project.report.save_html('pd-neut-cwl_ceb6-d20.html')

# %% [markdown]
# ## Save the project

# %%
project.save_as('pd-neut-cwl_ceb6-d20')
