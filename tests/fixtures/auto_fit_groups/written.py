"""The projects of the tests of the groups, each written under a name of its own.

The registry of the fits compares a project with what this file writes for its folder's name.
"""

from tests.fixtures.auto_fit_groups import mixing, projects

# What the two patterns with a peak mixing above 1 are made with.
LONG_TAILS = {
    'long-tails': {},
    'long-tails-noisy': {
        'mixing': 1.45,
        'noise': 10,
        'truth': {'adp_iso': 2.0},
        'start': {name: 0.25 * projects.TRUTH[name] for name in 'uvw'},
    },
}
# The cases whose patterns are the datasets of one project, fitted independently.
DATASETS = {
    'five-datasets': ('again', 'again-in-vain', 'broad', 'again', 'wrong-broad'),
    'two-datasets': ('broad', 'close'),
}


def project_files(name):
    """Return the project's files by their path; nothing in them is marked free."""
    if name in LONG_TAILS:
        return mixing.project_files(**LONG_TAILS[name])
    if name in DATASETS:
        return _datasets(DATASETS[name])
    return projects.project_files(name)


def _datasets(names):
    """Return one project with a dataset and a structure for each of the named cases."""
    files = {path: raw.decode() for path, raw in projects.project_files(names[0]).items()}
    files = {path: text for path, text in files.items() if not path.startswith(('exp', 'str'))}
    files['analysis/analysis.edi'] = files['analysis/analysis.edi'].replace(
        '_fitting_mode.type single', '_fitting_mode.type independent'
    )
    for number, name in enumerate(names):
        one = {path: raw.decode() for path, raw in projects.project_files(name).items()}
        files[f'experiments/bank{number}.edi'] = (
            one['experiments/bank.edi']
            .replace('data_bank', f'data_bank{number}', 1)
            .replace('\nfe ', f'\nfe{number} ', 1)
        )
        files[f'structures/fe{number}.edi'] = one['structures/fe.edi'].replace(
            'data_fe', f'data_fe{number}', 1
        )
    return {path: text.encode() for path, text in files.items()}
