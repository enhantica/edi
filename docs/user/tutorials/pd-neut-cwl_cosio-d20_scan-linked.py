"""Sequential magnetic fit: Co₂SiO₄, D20 scan linked from the data collection."""
# %% [markdown]
# # Sequential magnetic fit: Co₂SiO₄, D20 scan linked from the data collection
#
# The [213-pattern D20 scan](pd-neut-cwl_cosio-d20_scan-213f.ipynb) again, but the project holds
# none of the scan's files. Its experiment links the data collection entry that publishes them,
# with the number of files and one checksum of their list. edi downloads the files once into a
# data cache it shares between Python, the command line and the app, checks each one, and fits
# from there. Later fits read the cache without downloading anything.
#
# It opens the catalogue case `pd-neut-cwl_cosio-d20_scan-linked`: the same project the command
# line fits and the app's Examples open.

# %% [markdown]
# ## Import the library

# %%
import csv
from pathlib import Path

import easydiffraction as edi

# %% [markdown]
# ## Open the project
#
# Download the project from EasyDiffraction's collection and open it. It is small: a structure,
# one experiment without measured data, and the analysis.

# %%
project_path = edi.download_data('pd-neut-cwl_cosio-d20_scan-linked', destination='data')
project = edi.Project.load(project_path)
experiment = project.experiments['d20']
structure = project.structures['cosio']

# %% [markdown]
# ## The link
#
# The experiment's data source names the collection entry, the number of files, their total size
# and the checksum of the file list. The scan folder the analysis names is not in the project.

# %%
lines = (Path(project_path) / 'experiments/d20.edi').read_text(encoding='utf-8').splitlines()
print('\n'.join(line for line in lines if line.startswith('_data_source.')))
print('scan folder in the project:', (Path(project_path) / 'experiments/d20_scan').exists())

# %% [markdown]
# ## Fit the template
#
# The template is the 2.3 K pattern. The first fit downloads the scan's 213 files into the data
# cache and checks them; the template takes its data from its file there. Fit it alone first,
# with only the scale free, keeping the parameters the project frees for later.

# %%
project.analysis.fitting_mode = 'single'
saved = list(project.free_parameters)
for parameter in saved:
    parameter.free = False
experiment.linked_structures['cosio'].scale.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# Then every parameter the project frees: the cell, the profile, the displacements and the
# cobalt moments.

# %%
for parameter in saved:
    parameter.free = True

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# ## Fit the scan
#
# Back to the sequential mode. Each pattern is read from the data cache, from the lowest
# temperature up, each fit starting from the previous result.

# %%
project.analysis.fitting_mode = 'sequential'
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('d20')

# %% [markdown]
# ## The moments against temperature
#
# One row per pattern, in the order they were fitted.

# %%
results = Path(project_path) / 'analysis/results.csv'
with results.open(newline='', encoding='utf-8') as file:
    rows = list(csv.DictReader(file))
moments = [name for name in rows[0] if 'crystalaxis' in name and not name.endswith('_su')]
print(len(rows), 'rows; moment columns:', ', '.join(moments))

# %% [markdown]
# ## Save the project
#
# The saved project still links the collection entry: it stays small, and anyone who opens it
# gets the same files, checked against the same checksum.

# %%
project.save()
