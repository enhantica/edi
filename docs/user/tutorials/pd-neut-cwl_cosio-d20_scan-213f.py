"""Sequential magnetic fit: Co₂SiO₄, D20 scan from 2.3 K."""
# %% [markdown]
# # Sequential magnetic fit: Co₂SiO₄, D20 scan from 2.3 K
#
# Fit the olivine Co₂SiO₄ with its magnetic structure to the whole D20 cooling scan, 213 patterns
# from 497.4 K down to 2.3 K, one after another and from the lowest temperature up. First the fit
# is staged on the 2.3 K pattern, the scan's template; then each later pattern starts from the
# previous result. The cobalt moments stay free at every temperature, except the Co1 moment along
# c, which is held at 0, and fall towards zero near the Néel temperature, about 50 K.
#
# It builds the catalogue case `pd-neut-cwl_cosio-d20_scan-213f` step by step: the same project the
# command line fits and the app's Examples open. Its two Co sites share one displacement.

# %% [markdown]
# ## Import the library

# %%
import csv
import zipfile

import easydiffraction as edi

# %% [markdown]
# ## Define the project
#
# A new project is empty: it holds no structure and no experiment until you add them.

# %%
project = edi.Project(name='pd-neut-cwl_cosio-d20_scan-213f')

# %% [markdown]
# ## Define the structure
#
# Load the structure from EasyDiffraction's collection. Its CIF gives the space group, the cell and
# the atom sites.

# %%
path = edi.download_data('pd-neut-cwl_cosio-d20_scan-213f-cosio', destination='data')
project.structures.add_from_cif_path(path)
structure = project.structures['cosio']

# %%
project.display.structure('cosio')

# %% [markdown]
# ## Define the experiment
#
# Create the experiment from the measured data in EasyDiffraction's collection, then describe the
# instrument, the peak profile, the background and the structure it links.

# %%
data_path = edi.download_data('pd-neut-cwl_cosio-d20_scan-213f-d20-data', destination='data')
project.experiments.add_from_data_path(
    name='d20',
    data_path=data_path,
    sample_form='powder',
    beam_mode='constant wavelength',
    radiation_probe='neutron',
    scattering_type='bragg',
)
experiment = project.experiments['d20']
experiment.peak_profile.function = 'cwl_tch_pseudo_voigt_fcj'
experiment.absorption.type = 'cylinder-hewat'
experiment.instrument.name = 'D20'
experiment.instrument.facility = 'ILL'
experiment.instrument_profile.broad_gauss_u = 0.20643
experiment.instrument_profile.broad_gauss_v = -0.4441
experiment.instrument_profile.broad_gauss_w = 0.32317
experiment.instrument_profile.broad_lorentz_y = 0.03431
experiment.instrument_profile.asym_fcj_sl = 0.05551
experiment.instrument_profile.asym_fcj_dl = 0.05551
experiment.peak_profile.cutoff_widths = 8
experiment.absorption.mu_r = 0.230
experiment.instrument.setup_wavelength = 1.87
experiment.instrument.calib_twotheta_offset = 0.29433
experiment.excluded_regions.create(start=0, end=6)
experiment.excluded_regions.create(start=64.5, end=64.8)
experiment.excluded_regions.create(start=150, end=180)
experiment.linked_structures.create(structure_id='cosio', scale=1.817226)
experiment.background.create(position=6.0953, intensity=593.921)
experiment.background.create(position=11.8953, intensity=433.537)
experiment.background.create(position=13.9953, intensity=415.642)
experiment.background.create(position=21.7953, intensity=418.885)
experiment.background.create(position=27.1953, intensity=378.88)
experiment.background.create(position=40.9953, intensity=387.923)
experiment.background.create(position=41.7953, intensity=387.923)
experiment.background.create(position=46.7953, intensity=392.663)
experiment.background.create(position=46.8953, intensity=392.663)
experiment.background.create(position=49.5953, intensity=407.026)
experiment.background.create(position=53.3953, intensity=389.715)
experiment.background.create(position=55.4953, intensity=419.022)
experiment.background.create(position=63.9953, intensity=389.217)
experiment.background.create(position=69.9953, intensity=403.696)
experiment.background.create(position=93.7953, intensity=373.906)
experiment.background.create(position=97.9953, intensity=406.721)
experiment.background.create(position=121.5953, intensity=293.462)
experiment.background.create(position=132.3953, intensity=288.618)
experiment.background.create(position=135.8953, intensity=276.131)
experiment.background.create(position=139.0953, intensity=270.365)
experiment.background.create(position=149.9953, intensity=257.02)

# %% [markdown]
# The constraints the fit keeps, each between two named parameters (aliases).

# %%
project.analysis.aliases.create(id='biso_Co1', param=structure.atom_sites['Co1'].adp_iso)
project.analysis.aliases.create(id='biso_Co2', param=structure.atom_sites['Co2'].adp_iso)
project.analysis.constraints.create(id='biso_Co2', expression='biso_Co2 = biso_Co1')

# %%
project.save_as('pd-neut-cwl_cosio-d20_scan-213f')

# %% [markdown]
# The scan's patterns come from the collection as one archive. Unpack them into the project's
# folder and declare them as the scan the sequential fit runs over, from the last file up; it reads
# each pattern's temperature from its header.

# %%
scan_path = edi.download_data('pd-neut-cwl_cosio-d20_scan-213f-scan', destination='data')
with zipfile.ZipFile(scan_path) as archive:
    archive.extractall(project.location / 'experiments/d20_scan')
project.analysis.sequential_fit.data_dir = 'experiments/d20_scan'
project.analysis.sequential_fit.file_pattern = '*.dat'
project.analysis.sequential_fit.reverse = True
project.analysis.sequential_fit_extract.create(
    id='temperature', target='diffrn.ambient_temperature', pattern=r'^TEMP\s+([0-9.]+)'
)
project.save()

# %% [markdown]
# ## Stage the template fit
#
# The template is the 2.3 K pattern. Fit it alone first, in stages, so the scan starts from a
# good model: switch the fitting mode to a single fit, and start with nothing free. The peak widths
# and the asymmetry stay at their values throughout, since they describe the instrument.

# %%
project.analysis.fitting_mode = 'single'
for parameter in project.free_parameters:
    parameter.free = False

# %%
project.display.pattern('d20')

# %% [markdown]
# ## Perform the analysis
#
# ### Scale, 2θ zero and cell

# %%
experiment.linked_structures['cosio'].scale.free = True
experiment.instrument.calib_twotheta_offset.free = True
structure.cell.length_a.free = True
structure.cell.length_b.free = True
structure.cell.length_c.free = True

# %%
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# ### Background
#
# The 21 background points follow the level between the peaks.

# %%
for point in experiment.background:
    point.intensity.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# ### Atom positions

# %%
for site in structure.atom_sites:
    for coordinate in (site.fract_x, site.fract_y, site.fract_z):
        coordinate.free = not coordinate.symmetry_constrained

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# ### Displacements
#
# Co2's displacement follows Co1's by the project's constraint.

# %%
for site in structure.atom_sites:
    site.adp_iso.free = not site.adp_iso.user_constrained

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# ### Magnetic moments
#
# Last, the moments: Co1 along a and b, its component along c held at 0, and Co2 along b.

# %%
for parameter in (
    structure.atom_site_moment['Co1'].crystalaxis_x,
    structure.atom_site_moment['Co1'].crystalaxis_y,
    structure.atom_site_moment['Co2'].crystalaxis_y,
):
    parameter.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# ## Fit the scan
#
# Back to the sequential mode, with the template's free parameters. The fit can stop between
# patterns: here it stops after five, all below 3 K, and the rows it wrote stay.

# %%
project.analysis.fitting_mode = 'sequential'
fitted = []
result = project.fit_sequential(
    on_file_complete=lambda *args: fitted.append(args),
    should_cancel=lambda: len(fitted) >= 5,
)
print(result.status.name.lower(), 'after', len(fitted), 'patterns')

# %% [markdown]
# ## Resume
#
# Starting again continues with the first pattern that has no row yet, from the last fitted
# values. The whole scan takes a while.

# %%
result = project.fit_sequential(on_file_complete=lambda *args: fitted.append(args))
print(result.status.name.lower(), 'with', len(fitted), 'patterns fitted in all')

# %% [markdown]
# ## The moments against temperature
#
# One row per pattern, in the order they were fitted. The moment columns name their site and
# component.

# %%
results = project.location / 'analysis/results.csv'
with results.open(newline='', encoding='utf-8') as file:
    rows = list(csv.DictReader(file))
moments = [name for name in rows[0] if 'crystalaxis' in name and not name.endswith('_su')]
print(len(rows), 'rows; moment columns:', ', '.join(moments))

# %% [markdown]
# ## Report
#
# The HTML report draws the measured, calculated and difference patterns with the nuclear and the
# magnetic reflection positions, and lists the structure and the fit. Open it in a browser.

# %%
project.report.save_html('pd-neut-cwl_cosio-d20_scan-213f.html')

# %% [markdown]
# ## Save the project
#
# The fitted template and the scan results are in the project folder already; save the
# project once more after the fits.

# %%
project.save()
