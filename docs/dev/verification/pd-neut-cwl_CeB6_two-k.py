# %% [markdown]
# # CeB6 — powder neutron CW — magnetic order with two propagation vectors
#
# CeB6 orders magnetically with k₁ = (¼, ¼, 0) and k₂ = (¼, ¼, ½). The data are a D20 (ILL)
# difference pattern, 0.06 K minus 3.8 K, which holds only the magnetic peaks.
#
# **The reference** is external: FullProf's fit of the same pattern with the same peak profile.
# The data and model are FullProf's example `cedif4rf`.
#
# **The two models are written differently.** FullProf uses four Fourier waves on the cubic cell.
# edi uses the magnetic space group P_abam (BNS 55.360) in the 4a x 4b x 2c cell, with one
# symmetry-mode amplitude for each of the two cerium orbits. In a pattern of magnetic peaks only,
# the scale and the size of the moments cannot both be fitted, so the scale is FullProf's. FullProf
# scales per cubic cell and edi per magnetic cell, which holds 32 of them, so it is divided by 32².
#
# **What is compared:** the moment on each orbit and the peak mixing η, each within FullProf's
# standard uncertainty, and Rwp within 5 % of FullProf's.

# %%
import re
import shutil
import tempfile
from pathlib import Path

from edi import Project
from edi import verification as verify

# %% [markdown]
# ## Load the project and FullProf's results

# %%
ROOT = Path(verify.bundled_reference_dir()).parents[2]
CASE = ROOT / 'docs/user/cli/pd-neut-cwl_ceb6-d20'
# FullProf's name for the atom that each of edi's cerium orbits starts from
FULLPROF_ATOMS = {'Ce_1': 'CeB1', 'Ce_2': 'CeA1'}
MAX_RWP_DIFFERENCE = 0.05

# The fit writes its results beside the project, so it works on a copy
work = Path(tempfile.mkdtemp()) / 'project'
shutil.copytree(CASE / 'project', work)
project = Project.load(str(work))
structure = project.structures['ceb6_55_360']
experiment = project.experiments['d20']
summary = (CASE / 'fullprof/fit.sum').read_text(encoding='utf-8', errors='replace')


def fullprof_moment(atom: str) -> tuple[float, float]:
    """Return FullProf's Rx of an atom and its standard uncertainty, in Bohr magnetons."""
    # The moment rows follow the coordinate rows of the same atoms
    rows = re.findall(rf'^ *{atom} +(-?\d+\.\d+)\( *(\d+)\)', summary, re.MULTILINE)
    value, digits = rows[-1]
    return float(value), int(digits) * 10.0 ** -len(value.split('.')[1])


def fullprof_numbers(pattern: str) -> tuple[float, ...]:
    """Return the numbers that a pattern finds in FullProf's summary."""
    return tuple(float(number) for number in re.search(pattern, summary).groups())


fullprof_eta = fullprof_numbers(r'Eta\(p-v\) or m\(p-vii\) : +(\S+) +(\S+)')
(fullprof_rwp,) = fullprof_numbers(r'Rwp: +(\S+)')

# %% [markdown]
# ## Fit the two amplitudes and η

# %%
scale = experiment.linked_structures['ceb6_55_360'].scale
print(f'Scale {scale.value:.8f}, free: {scale.free}')
result = project.analysis.fit()
print(f'Rwp {100 * result.rwp:.2f}%, reduced χ² {result.reduced_chi_square:.2f}')

# %% [markdown]
# ## Compare with FullProf

# %%
comparisons = [
    (
        f'My of {atom}, μB',
        structure.atom_site_moment[atom].crystalaxis_y.value,
        *fullprof_moment(name),
    )
    for atom, name in FULLPROF_ATOMS.items()
]
comparisons.append(('η', experiment.peak_profile.mixing_eta_0.value, *fullprof_eta))

failures = []
if not result.success:
    failures.append('the fit did not converge')
print('Quantity          edi      FullProf')
for name, fitted, expected, su in comparisons:
    print(f'{name:<14} {fitted:7.4f}  {expected:7.4f}({su:.4f})')
    if abs(fitted - expected) > su:
        failures.append(f'{name}: {fitted:.4f}, FullProf {expected:.4f}({su:.4f})')
print(f'{"Rwp, %":<14} {100 * result.rwp:7.2f}  {fullprof_rwp:7.2f}')
if abs(100 * result.rwp - fullprof_rwp) > MAX_RWP_DIFFERENCE * fullprof_rwp:
    failures.append(f'Rwp {100 * result.rwp:.2f}%, FullProf {fullprof_rwp:.2f}%')
if failures:
    raise ValueError('; '.join(failures))

# %% [markdown]
# ## The fitted pattern

# %%
if not verify.plotting_disabled():
    project.display.pattern('d20')
