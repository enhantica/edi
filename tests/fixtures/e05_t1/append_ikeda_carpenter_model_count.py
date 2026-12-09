"""Project the frozen Si SEPD selected-model count onto the Ikeda-Carpenter profile."""

import hashlib
import json
from pathlib import Path

from tests.fixtures.e04_t1.generate import PROFILES, scalars
from tests.fixtures.example_catalogue.current_selection import SEPD_IKEDA_CARPENTER

CLI = Path(__file__).resolve().parents[3] / 'docs/user/cli'
BASE = 'pd-neut-tof_si-sepd'


def main():
    old, new = (CLI / case / 'project' for case in (BASE, SEPD_IKEDA_CARPENTER))
    relative = 'experiments/sepd.edi'
    old_experiment, new_experiment = old / relative, new / relative
    if (old / 'structures/si.edi').read_bytes() != (new / 'structures/si.edi').read_bytes():
        raise ValueError('The count projection requires identical silicon structures')

    for experiment, profile in (
        (old_experiment, 'tof-jorgensen-von-dreele'),
        (new_experiment, 'tof-ikeda-carpenter'),
    ):
        fields = scalars(experiment)
        expected = {*PROFILES[profile], 'type', 'cutoff_fwhm'}
        actual = {name.removeprefix('_peak.') for name in fields if name.startswith('_peak.')}
        if fields.get('_peak.type') != profile or actual != expected:
            raise ValueError(f'The count projection requires the complete {profile} declaration')
    old_rows, new_rows = (
        [line for line in path.read_text().splitlines() if not line.startswith('_peak.')]
        for path in (old_experiment, new_experiment)
    )
    if old_rows != new_rows:
        raise ValueError('Only the peak declaration may change the Si SEPD experiment')

    path = Path(__file__).with_name('model_counts.json')
    manifest = json.loads(path.read_text())
    if any(row['id'] == SEPD_IKEDA_CARPENTER for row in manifest['cases']):
        raise ValueError('The count append cannot replace an existing witness')
    base = next(row for row in manifest['cases'] if row['id'] == BASE)
    names = base['parameter_names'].copy()
    names[names.index('sepd.peak.decay_beta_1')] = 'sepd.peak.storage_kappa'
    manifest['cases'].append({
        'id': SEPD_IKEDA_CARPENTER,
        'n_parameters': len(names),
        'parameter_names': names,
        'experiments': base['experiments'],
        'reference_projection': {
            'source_case': BASE,
            'rule': (
                'Frozen external Si SEPD selected model. FullProf Npr 13 substitutes storage '
                'kappa for the second decay coefficient while retaining the other pulse '
                'and width slots. Structure, instrument, background and observations match.'
            ),
            'input_sha256': {
                file.relative_to(new).as_posix(): hashlib.sha256(file.read_bytes()).hexdigest()
                for file in sorted(new.rglob('*.edi'))
            },
        },
    })
    path.write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'Appended Ikeda-Carpenter selected-model count: {len(names)}')


if __name__ == '__main__':
    main()
