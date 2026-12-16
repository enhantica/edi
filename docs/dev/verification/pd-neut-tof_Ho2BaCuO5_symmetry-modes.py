# %% [markdown]
# # Ho2BaCuO5 — four neutron TOF banks — symmetry modes
#
# Ho2BaCuO5 at 1.5 K on four WISH bank pairs, fitted together. The displacive symmetry modes of
# the parent group Pnma describe the nuclear structure, and magnetic modes the magnetic order, in
# the magnetic space group P2₁'/c. Ho2O3 is a small second phase.
#
# **The reference** is external: FullProf's refinement of the same four patterns, from the
# FullProf Suite examples (J. Rodríguez-Carvajal, ILL). edi fits with the free parameters that
# FullProf has, 248 of them, from a start moved away from FullProf's minimum.
#
# **What is compared:** every magnetic mode amplitude that FullProf refines. Each must come out
# within FullProf's own standard uncertainty. FullProf's amplitudes are converted to edi's
# convention; the case's `PROVENANCE.md` gives the factors. The profiles are not compared, because
# FullProf evaluates the absorption of all banks at the angle of the last one.

# %%
import json
import shutil
import tempfile
from pathlib import Path

from edi import Project
from edi import verification as verify

# %% [markdown]
# ## Load the project and FullProf's amplitudes

# %%
ROOT = Path(verify.bundled_reference_dir()).parents[2]
CASE = ROOT / 'docs/user/cli/pd-neut-tof_ho2bacuo5-wish'
PHASE = 'Ho2BaCuO5'
MODE_PREFIX = f'param.{PHASE}.iso_magneticmode.'

# The fit writes its results beside the project, so it works on a copy
work = Path(tempfile.mkdtemp()) / 'project'
shutil.copytree(CASE / 'project', work)
project = Project.load(str(work))
quantities = json.loads((CASE / 'expected.json').read_text(encoding='utf-8'))['quantities']
# Mode number: (amplitude, standard uncertainty), in Bohr magnetons
fullprof = {
    name.removeprefix(MODE_PREFIX).split('.')[0]: (row['value'], row['tol_abs'])
    for name, row in quantities.items()
    if name.startswith(MODE_PREFIX) and row['kind'] == 'reference'
}
fullprof_free = int(quantities['n_free']['value'])

# %% [markdown]
# ## Fit the four patterns

# %%
result = project.analysis.fit()
print(f'{len(result.values)} free parameters, FullProf has {fullprof_free}')
print(f'reduced χ² {result.reduced_chi_square:.2f}, Rwp {100 * result.rwp:.2f}%')

# %% [markdown]
# ## Compare the magnetic mode amplitudes

# %%
failures = []
if not result.success:
    failures.append('the fit did not converge')
if len(result.values) != fullprof_free:
    failures.append(f'{len(result.values)} free parameters, FullProf has {fullprof_free}')
if not fullprof:
    failures.append('no FullProf amplitudes found')
# The amplitudes of modes 1, 2, 3 and on, in that order
modes = [
    parameter
    for parameter in project.structures[PHASE].parameters
    if parameter.name == 'value' and parameter.units == 'bohr_magnetons'
]
if sum(mode.free for mode in modes) != len(fullprof):
    failures.append(f'edi fits other magnetic modes than the {len(fullprof)} of FullProf')
print('Mode   FullProf          edi      difference / s.u.')
for mode, (amplitude, su) in fullprof.items():
    fitted = modes[int(mode) - 1].value
    distance = (fitted - amplitude) / su
    print(f'{mode:>4} {amplitude:9.4f}({su:.4f}) {fitted:9.4f} {distance:9.2f}')
    if abs(distance) > 1:
        failures.append(f'mode {mode}: {fitted:.4f} μB, FullProf {amplitude:.4f}({su:.4f}) μB')
if failures:
    raise ValueError('; '.join(failures))

# %% [markdown]
# ## The fitted patterns

# %%
if not verify.plotting_disabled():
    for bank in ('wish_5_6', 'wish_4_7', 'wish_3_8', 'wish_2_9'):
        project.display.pattern(bank)
