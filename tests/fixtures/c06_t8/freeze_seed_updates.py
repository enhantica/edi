"""Seal decided seed updates before the unchanged historical source-byte gates."""

import argparse
import hashlib
import json
import re
import subprocess
import zipfile
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.c06_t8.variant_name_projection import restore_variant_name
from tests.fixtures.metadata_transition.schema_six_inputs import reverse_spans

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).parent
RETIRED = {'fast-descent-linear-snap', 'fast-descent-guarded-linear-snap'}
GROUPED_WISH = {
    f'docs/user/cli/{case}/expected.json': commit
    for case, commit in (
        ('pd-neut-tof_ncaf-wish-2bank_start-3', '6eaa91d6a678ffb3cda5c4e279da615078e1e554'),
        ('pd-neut-tof_ncaf-wish-3bank_start-5', 'bae2d64e088ae0db5ffd987a50b40d3f0c10a436'),
    )
}

# The fit rejects a negative Lorentzian peak width: the commit holds the pin before that change.
LORENTZIAN_WIDTH = {
    'docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f/expected.json': (
        '95350f77a8cf06a80846705f7488038ac17e978e'
    ),
}


def grouped_wish_entry(name, commit, seed):
    after = subprocess.check_output(['git', 'show', f'{commit}:{name}'], cwd=ROOT)
    before = subprocess.check_output(['git', 'show', f'{commit}^:{name}'], cwd=ROOT)
    assert (ROOT / name).read_bytes() == after, (
        'The live WISH pin matches the complete committed grouping change'
    )
    assert experiment_blocks.historical_pin_bytes(name, after) == before, (
        'Grouping adds only the packed bank file declaration to the WISH pin'
    )
    assert hashlib.sha256(before).hexdigest() == seed['current_sha256'], (
        'The grouped WISH receipt starts at the authenticated seed'
    )
    return {'source_commit': commit, 'sha256': hashlib.sha256(after).hexdigest()}


def capture_grouped_wish(document):
    entries = document['files']
    for name, commit in GROUPED_WISH.items():
        entries[name]['grouped'] = grouped_wish_entry(name, commit, entries[name])


def capture_lorentzian_width(document):
    for name, commit in LORENTZIAN_WIDTH.items():
        before = subprocess.check_output(['git', 'show', f'{commit}:{name}'], cwd=ROOT)
        after = (ROOT / name).read_bytes()
        verify(json.loads(before), json.loads(after))
        document['files'][name]['lorentzian_width'] = reverse_spans(before, after)


def pin_changes(old, new, trail=()):
    if isinstance(old, dict) and isinstance(new, dict):
        removed = old.keys() - new.keys()
        assert not new.keys() - old.keys() and removed <= RETIRED, (
            'Only the two explicitly retired strategy branches may leave a retained seed'
        )
        for name in removed:
            assert all(
                row.get('kind') == 'regression-pin' for row in old[name]['quantities'].values()
            ), 'A retired strategy branch cannot conceal an independent physical reference'
        return [list(trail + (name,)) for name in sorted(removed)] + [
            change for name in new for change in pin_changes(old[name], new[name], trail + (name,))
        ]
    if old == new:
        return []
    assert trail[-1:] == ('value',) or trail == ('edi', 'quantities', 'iterations', 'kind'), (
        'Seed updates preserve every schema field, reference kind and tolerance except the named '
        'iteration classification'
    )
    return [list(trail)]


def stop_entry(analysis_name, stop_row):
    current_analysis = (ROOT / analysis_name).read_bytes()
    with zipfile.ZipFile(ROOT / 'tests/fixtures/metadata_transition/task-inputs.zip') as archive:
        legacy_analysis = archive.read(stop_row['after_sha256'])
    assert hashlib.sha256(legacy_analysis).hexdigest() == stop_row['after_sha256'], (
        'The stop-rule set transition authenticates the complete existing legacy source'
    )
    assert legacy_analysis == subprocess.check_output(
        ['git', 'show', 'a452ce5^:' + analysis_name], cwd=ROOT
    ), (
        'The retained legacy source must equal the complete committed parent of the selector '
        'migration'
    )
    legacy_tag = b'_minimizer.stop_rule shift_su\n'
    assert (
        legacy_analysis.count(legacy_tag) == 1
        and legacy_analysis.replace(legacy_tag, b'') == current_analysis
    ), (
        'The current default-set declaration removes only its legacy scalar; all other source '
        'bytes remain'
    )
    assert current_analysis == subprocess.check_output(
        ['git', 'show', 'a452ce5:' + analysis_name], cwd=ROOT
    ), 'The default-set transition is exactly the committed selector migration'
    return {
        'kind': 'default-stop-rule-set',
        'current_sha256': hashlib.sha256(current_analysis).hexdigest(),
        'previous_sha256': stop_row['after_sha256'],
        'source_commit': 'a452ce52ec19ba696412af61f21ddb36699c5a2f',
        'effective_rules': ['chi_square_change', 'shift_su'],
    }


def verify(a, b, trail=()):
    if isinstance(a, dict) and isinstance(b, dict):
        if a.get('kind') == 'reference' and trail != (
            'edi',
            'quantities',
            'iterations',
        ):
            assert a == b, (
                'Every independent physical reference and its tolerance remains unchanged'
            )
        for key in a.keys() & b.keys():
            verify(a[key], b[key], trail + (key,))


def seed_entry(name, historical):
    current = restore_variant_name(name, (ROOT / name).read_bytes())
    grouping_commit = GROUPED_WISH.get(name)
    if grouping_commit:
        current = experiment_blocks.historical_pin_bytes(name, current)
    if name in LORENTZIAN_WIDTH:
        current = subprocess.check_output(
            ['git', 'show', f'{LORENTZIAN_WIDTH[name]}:{name}'], cwd=ROOT
        )
    old = historical.encode()
    if current != old:
        left, right = json.loads(old), json.loads(current)
        changes = pin_changes(left, right)

        verify(left, right)
        return {
            'kind': 'regression-and-retired-strategy-update',
            'current_sha256': hashlib.sha256(current).hexdigest(),
            'previous_sha256': hashlib.sha256(old).hexdigest(),
            'changed_paths': changes,
            'source_commits': subprocess.check_output(
                [
                    'git',
                    'log',
                    '-5',
                    '--format=%H',
                    f'{grouping_commit}^' if grouping_commit else 'HEAD',
                    '--',
                    name,
                ],
                cwd=ROOT,
                text=True,
            ).splitlines(),
        }
    return None


def main():
    source = json.loads(
        (ROOT / 'tests/fixtures/c34_t23_cli_projects/source-objects.json').read_text()
    )['projects']
    ids = json.loads((ROOT / 'tests/fixtures/c34_t23_cli_projects/project-ids.json').read_text())[
        'source_to_project'
    ]
    history = json.loads(
        (ROOT / 'tests/fixtures/example_catalogue/retention-adaptations.json').read_text()
    )['files']
    metadata = json.loads((ROOT / 'tests/fixtures/metadata_transition/sources.json').read_text())[
        'files'
    ]
    removed_paths = set(
        subprocess.check_output(
            ['git', 'diff-tree', '--no-commit-id', '--name-only', '-r', 'de09a36'],
            cwd=ROOT,
            text=True,
        ).splitlines()
    )
    stop_inputs = json.loads(
        (ROOT / 'tests/fixtures/metadata_transition/task-inputs.json').read_text()
    )['files']
    entries = {}
    for seed in source:
        analysis_name = f'docs/user/cli/{ids[seed]}/project/analysis/analysis.edi'
        entries[analysis_name] = stop_entry(analysis_name, stop_inputs[analysis_name])

        name = f'docs/user/cli/{ids[seed]}/expected.json'
        if name in history:
            entry = seed_entry(name, history[name]['after'])
            if entry is not None:
                entries[name] = entry

        for path in (ROOT / f'docs/user/cli/{ids[seed]}/project').rglob('*.edi'):
            name = path.relative_to(ROOT).as_posix()
            row = metadata.get(name)
            if name not in removed_paths:
                continue
            current = path.read_bytes()
            # The absorption retirement removed one exact zero scalar;
            # no live compatibility member is restored.
            old = subprocess.check_output(['git', 'show', 'de09a36^:' + name], cwd=ROOT)
            if row is not None:
                assert hashlib.sha256(old).hexdigest() == row['after_sha256'], (
                    'The absorption comparison retains the authenticated complete descriptive '
                    'source'
                )
            removed = re.findall(rb'(?m)^_absorption\.abscor2[^\n]*\n', old)
            assert (
                removed == [b'_absorption.abscor2 0.0\n']
                and old.replace(removed[0], b'') == current
            ), (
                'Only the exact retired zero absorption scalar may differ from the historical '
                'source'
            )
            entries[name] = {
                'kind': 'removed-zero-absorption-scalar',
                'current_sha256': hashlib.sha256(current).hexdigest(),
                'previous_sha256': hashlib.sha256(old).hexdigest(),
                'removed': removed[0].decode(),
                'source_commit': 'de09a36',
            }
    output = {
        'claim': 'Exact source-only stages; historical captures and every scientific '
        'reference/tolerance retained',
        'files': entries,
    }
    committed = json.loads(
        subprocess.check_output(
            ['git', 'show', 'HEAD:tests/fixtures/c06_t8/seed-updates.json'], cwd=ROOT, text=True
        )
    )['files']
    capture_grouped_wish(output)
    capture_lorentzian_width(output)
    for name, row in output['files'].items():
        previous = committed.get(name)
        if previous is not None and {
            key: value for key, value in row.items() if key != 'source_commits'
        } == {key: value for key, value in previous.items() if key != 'source_commits'}:
            # A merge's history simplification cannot rewrite an unchanged source receipt.
            output['files'][name] = previous
    (HERE / 'seed-updates.json').write_text(json.dumps(output, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--wish-grouping', action='store_true')
    parser.add_argument('--lorentzian-width', action='store_true')
    arguments = parser.parse_args()
    if arguments.wish_grouping or arguments.lorentzian_width:
        target = HERE / 'seed-updates.json'
        document = json.loads(target.read_text())
        if arguments.wish_grouping:
            capture_grouped_wish(document)
        if arguments.lorentzian_width:
            capture_lorentzian_width(document)
        target.write_text(json.dumps(document, indent=2) + '\n')
    else:
        main()
