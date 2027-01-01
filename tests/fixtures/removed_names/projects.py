"""Projects whose aliases and constraints partly belong to what a test removes."""

import re
import shutil
import tempfile
from pathlib import Path

from tests.fixtures.constraint_expressions.project import materialize

EXAMPLES = Path(__file__).parents[1] / 'projects'
# The names of the published example, on the parameters of its fixed copy. `x_s_l = n_s_l` ties the
# two experiments, so that one of its sides stays when D1A goes.
PBSO4_ALIASES = {
    'n_s_l': 'd1a.instrument_profile.asym_bb_a0',
    'n_d_l': 'd1a.instrument_profile.asym_bb_b0',
    'x_s_l': 'lab.instrument_profile.asym_bb_a0',
    'x_d_l': 'lab.instrument_profile.asym_bb_b0',
}
PBSO4_CONSTRAINTS = {
    'constraint_1': 'n_d_l = n_s_l',
    'constraint_2': 'x_d_l = x_s_l',
    'constraint_3': 'x_s_l = n_s_l',
}


def relate(root, aliases, constraints):
    """Write the alias and constraint rows into the project's analysis file."""
    analysis = Path(root) / 'analysis/analysis.edi'
    rows = '\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
    rows += ''.join(f'{name} {target}\n' for name, target in aliases.items())
    if constraints:
        rows += '\nloop_\n_constraint.id\n_constraint.expression\n'
        rows += ''.join(f'{name} "{text}"\n' for name, text in constraints.items())
    analysis.write_text(analysis.read_text(encoding='utf-8') + rows, encoding='utf-8')
    return Path(root)


def change(path, old, new):
    text = path.read_text(encoding='utf-8')
    if text.count(old) != 1:
        raise ValueError(f'{path.name} needs {old!r} once')
    path.write_text(text.replace(old, new), encoding='utf-8')


def pbso4(root, aliases=PBSO4_ALIASES, constraints=PBSO4_CONSTRAINTS):
    """The joint example of D1A neutrons and laboratory X-rays, its fit cut to a few steps."""
    shutil.copytree(EXAMPLES / 'pd-neut-xray-cwl_pbso4-d1a-lab/project', root)
    root = Path(root)
    for name in ('d1a', 'lab'):
        file = root / 'experiments' / f'{name}.edi'
        change(
            file, '_instrument_profile.asym_bb_a0 0()', '_instrument_profile.asym_bb_a0 0.02(3)'
        )
        change(
            file, '_instrument_profile.asym_bb_b0 0()', '_instrument_profile.asym_bb_b0 0.02(3)'
        )
    analysis = root / 'analysis/analysis.edi'
    text = re.sub(r'(?m)^_minimizer\.max_iterations .*\n', '', analysis.read_text('utf-8'))
    analysis.write_text(
        text.replace(
            '_minimizer.type crysta\n', '_minimizer.type crysta\n_minimizer.max_iterations 3\n'
        ),
        encoding='utf-8',
    )
    return relate(root, aliases, constraints)


def without_d1a_file(root):
    """The example after its D1A file was deleted by hand, with the names still there."""
    root = pbso4(root)
    (root / 'experiments/d1a.edi').unlink()
    change(root / 'analysis/analysis.edi', 'd1a 0.5\n', '')
    return root


def without_d1a_names(root):
    """That project once its user has deleted the rows that need D1A too."""
    analysis = without_d1a_file(root) / 'analysis/analysis.edi'
    gone = {'n_s_l', 'n_d_l', 'constraint_1', 'constraint_3'}
    lines = analysis.read_text(encoding='utf-8').splitlines()
    kept = [line for line in lines if line.split(' ')[0] not in gone]
    analysis.write_text('\n'.join(kept) + '\n', encoding='utf-8')
    return Path(root)


def measured(path):
    """The measured rows of an experiment file, as numbers, whatever other columns it has."""
    lines = iter(path.read_text(encoding='utf-8').splitlines())
    line = next(line for line in lines if line.startswith('_data.'))
    columns = []
    while line.startswith('_data.'):
        columns.append(line.strip())
        line = next(lines)
    wanted = ('_data.two_theta', '_data.intensity_meas', '_data.intensity_meas_su')
    places = [columns.index(name) for name in wanted]
    found = []
    while line.strip():
        fields = line.split()
        found.append(tuple(float(fields[place]) for place in places))
        line = next(lines, '')
    return found


def staged_project_files(staged):
    """What the fit policy compares a project with before a test may fit it (fit-sites.yml)."""
    write = {
        'pbso4': pbso4,
        'without-d1a-file': without_d1a_file,
        'without-d1a-names': without_d1a_names,
    }.get(staged.name)
    kind, _, boxes = staged.name.partition('-')
    if write is None and kind in AUTO_FIT:
        with tempfile.TemporaryDirectory() as folder:
            return tree(auto_fit(Path(folder) / 'project', kind, ticked=boxes == 'ticked'))
    if write is None:
        # Saved by edi after the removal: the same laboratory pattern and no other.
        source = EXAMPLES / 'pd-neut-xray-cwl_pbso4-d1a-lab/project/experiments/lab.edi'
        only = [path.name for path in (staged / 'experiments').iterdir()] == ['lab.edi']
        if not only or measured(staged / 'experiments/lab.edi') != measured(source):
            return {}
        return tree(staged)
    with tempfile.TemporaryDirectory() as folder:
        return tree(write(Path(folder) / 'project'))


def tree(root):
    return {
        path.relative_to(root).as_posix(): path.read_bytes()
        for path in Path(root).rglob('*')
        if path.is_file()
    }


def small(root, aliases, constraints):
    """Two structures, a bank that links both and has a texture row, and a twin of that bank."""
    materialize(root, second_structure=True)
    bank = Path(root) / 'experiments/bank.edi'
    change(
        bank,
        'other 0\n',
        """other 0.4

loop_
_preferred_orientation.structure_id
_preferred_orientation.march_r
_preferred_orientation.index_h
_preferred_orientation.index_k
_preferred_orientation.index_l
_preferred_orientation.march_random_fract
phase 0.9 0 0 1 0
other 0.8 0 0 1 0
""",
    )
    twin = bank.read_text(encoding='utf-8').replace('data_bank', 'data_twin')
    (bank.parent / 'twin.edi').write_text(twin, encoding='utf-8')
    change(
        Path(root) / 'analysis/analysis.edi',
        '_fitting_mode.type single',
        '_fitting_mode.type joint',
    )
    return relate(root, aliases, constraints)


def crystal(root, aliases, constraints):
    """The small project with its first structure alone and one bank."""
    materialize(root)
    return relate(root, aliases, constraints)


def example(root, name):
    """A disposable copy of a published example."""
    shutil.copytree(EXAMPLES / name / 'project', root)
    return Path(root)


AUTO_FIT = {
    # A value of the background and one of the absorption follow another background value.
    'powder': (
        'pd-neut-cwl_lbco-hrpt',
        {
            'first': 'hrpt.background.1.intensity',
            'second': 'hrpt.background.2.intensity',
            'radius': 'hrpt.absorption.mu_r',
        },
        {'flat': 'second = first', 'absorbed': 'radius = first / 500'},
    ),
    # The size of the crystal follows that of its domains, both of the extinction.
    'crystal': (
        'sc-neut-cwl_tb2ti2o7-heidi_isotropic-extinction',
        {
            'size': 'heidi.extinction.crystal_radius',
            'domain': 'heidi.extinction.domain_radius',
        },
        {'tied': 'size = domain / 1000'},
    ),
}


def auto_fit(root, name, *, ticked):
    """An example with constraints on what Auto fit may try; `ticked` leaves its Free boxes."""
    source, aliases, constraints = AUTO_FIT[name]
    root = example(root, source)
    (experiment,) = (root / 'experiments').glob('*.edi')
    if name == 'powder':
        absorbing = '_absorption.type cylinder-hewat\n_absorption.mu_r 0.1\n\n_background.type'
        change(experiment, '_background.type', absorbing)
    if not ticked:
        for file in (experiment, *(root / 'structures').glob('*.edi')):
            text = file.read_text(encoding='utf-8')
            file.write_text(re.sub(r'(\d)\(\d*\)', r'\1', text), encoding='utf-8')
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n\n_fitting_mode.type single\n', encoding='utf-8'
    )
    return relate(root, aliases, constraints)


def large(root, aliases, constraints, *, points=1500):
    """The small project with many background points in both banks, each point a parameter."""
    small(root, aliases, constraints)
    rows = ''.join(f'p{i} {20 + 80 * i / (points - 1):.6f} 3\n' for i in range(points))
    for name in ('bank', 'twin'):
        change(Path(root) / f'experiments/{name}.edi', 'left 20 3\nright 100 9\n', rows)
    return Path(root)
