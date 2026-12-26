"""Type IV magnetic structure fit: NiO, simulated D20 pattern."""
# %% [markdown]
# # Type IV magnetic structure fit: NiO, simulated D20 pattern
#
# Fit the magnetic structure of NiO to a constant-wavelength neutron powder pattern. The pattern
# is simulated: edi calculated it from the published structure on a D20-like instrument
# (wavelength 1.87 Å) and counting noise was added, so the fitted values can be compared with the
# ones the pattern came from. The case's PROVENANCE.md lists them.
#
# NiO orders with k = (½, ½, ½) of its face-centred cubic cell. The magnetic cell doubles each
# cubic axis, and the magnetic space group C_c2/c is a Type IV group: half of its centring
# translations reverse time. The Ni moment has the form (My, My, Mz).
#
# It builds the catalogue case `pd-neut-cwl_nio-d20_synthetic` step by step: the same project the
# command line fits and the app's Examples open.

# %% [markdown]
# ## Import the library

# %%
import easydiffraction as edi

# %% [markdown]
# ## Define the project
#
# A new project is empty: it holds no structure and no experiment until you add them.

# %%
project = edi.Project(name='pd-neut-cwl_nio-d20_synthetic')

# %% [markdown]
# ## Define the structure
#
# Load the structure from EasyDiffraction's collection. Its CIF gives the magnetic space group, its
# operations and centring translations, the cell, the atom sites and the Ni moment.

# %%
path = edi.download_data('pd-neut-cwl_nio-d20_synthetic-nio', destination='data')
project.structures.add_from_cif_path(path)
structure = project.structures['nio']

# %%
project.display.structure('nio')

# %% [markdown]
# A time-reversing translation is a centring vector whose last entry is -1. A Type IV group has
# them; the other magnetic groups do not.

# %%
centerings = structure.space_group_symop_magn_centering
anti_translations = [xyz for _, xyz in centerings if xyz.endswith(',-1')]
print(len(centerings), 'centring vectors,', len(anti_translations), 'reverse time')

# %% [markdown]
# ## Define the experiment
#
# Create the experiment from the simulated pattern in EasyDiffraction's collection, then describe
# the instrument, the peak profile, the background and the structure it links. These are the
# values the pattern was calculated with, except the scale and the Gaussian width W, which start
# away from them.

# %%
data_path = edi.download_data('pd-neut-cwl_nio-d20_synthetic-d20-data', destination='data')
project.experiments.add_from_data_path(
    name='d20',
    data_path=data_path,
    sample_form='powder',
    beam_mode='constant wavelength',
    radiation_probe='neutron',
    scattering_type='bragg',
)
experiment = project.experiments['d20']
experiment.peak_profile.function = 'cwl_tch_pseudo_voigt'
experiment.instrument.name = 'D20'
experiment.instrument.facility = 'ILL'
experiment.instrument.setup_wavelength = 1.87
experiment.instrument.calib_twotheta_offset = 0
experiment.instrument_profile.broad_gauss_u = 0.27
experiment.instrument_profile.broad_gauss_v = -0.59
experiment.instrument_profile.broad_gauss_w = 0.6
experiment.peak_profile.cutoff_widths = 8
experiment.linked_structures.create(structure_id='nio', scale=0.07)
experiment.microstructure.create(structure_id='nio', size_model='isotropic', size_lorentz=0.02)
experiment.background.create(position=10, intensity=300)
experiment.background.create(position=150, intensity=300)

# %%
project.display.pattern('d20')

# %% [markdown]
# ## Perform the analysis
#
# Two stages free the three values that start away from the generating ones.
#
# ### Scale and peak width
#
# The first stage frees the scale and the Gaussian width W, with the moment held. The strong
# nuclear peaks, from scattering by the atoms' nuclei, set both, so they do not take up the error
# of the starting moment.

# %%
experiment.linked_structures['nio'].scale.free = True
experiment.instrument_profile.broad_gauss_w.free = True

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# ### Magnetic moment
#
# The second stage frees the size of the moment, which the purely magnetic peaks set, such as the
# first one near 2θ = 22°. A powder pattern hardly tells its direction in this cubic cell, so a
# constraint holds the published one, (1, 1, -2): z is -2 times y. The x component follows y by
# symmetry.

# %%
moment = structure.atom_site_moment['Ni']
project.analysis.aliases.create(id='moment_y', param=moment.crystalaxis_y)
project.analysis.aliases.create(id='moment_z', param=moment.crystalaxis_z)
project.analysis.constraints.create(id='moment_z', expression='moment_z = -2 * moment_y')
moment.crystalaxis_y.free = True
project.display.constraints()

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# The pattern was calculated with the scale 0.1, W 0.41 and the moment (0.78, 0.78, -1.56) μB.

# %%
project.display.fit.correlations()

# %%
project.display.structure('nio')

# %% [markdown]
# ## Report
#
# The HTML report draws the measured, calculated and difference patterns with the reflection
# positions, and lists the structures, the experiments and the fit. Open it in a browser.

# %%
project.report.save_html('pd-neut-cwl_nio-d20_synthetic.html')

# %% [markdown]
# ## Save the project

# %%
project.save_as('pd-neut-cwl_nio-d20_synthetic')
