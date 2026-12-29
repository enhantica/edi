"""Record added or changed project inputs without replacing historical byte pins."""

import argparse
import hashlib
import json
from pathlib import Path

from tests.fixtures.c34_t28_baseline.generate_bytes import hashes as reference_hashes
from tests.fixtures.cwl_family.historical import original_tokens
from tests.fixtures.metadata_transition import example_starts

ROOT = Path(__file__).resolve().parents[3]
FOLDER = Path(__file__).resolve().parent
ADDITIONS = (
    'lam7o3-p021',
    'single-crystal-joint-larson',
    'single-crystal-senju-taurine-converged',
)
CATALOGUE_ADDITIONS = (
    'pd-neut-cwl_cosio-d20_2k',
    'pd-neut-cwl_cosio-d20_scan-213f',
)


def hashes(folder):
    return {
        path.relative_to(folder).as_posix(): hashlib.sha256(
            original_tokens(path.read_bytes())
        ).hexdigest()
        for path in sorted(folder.rglob('*'))
        if path.is_file()
    }


def main(selected=()):
    baseline = json.loads((ROOT / 'tests/fixtures/c34_t28_baseline/saved-bytes.json').read_text())
    previous = baseline['post_feature_fixed_points']
    prior = json.loads((FOLDER / 'input-transitions.json').read_text()) if selected else {}
    cases = dict(prior.get('cases', {}))
    catalogue = {'repo:docs/user/cli/' + name + '/project' for name in CATALOGUE_ADDITIONS}
    eligible = set(previous) | {'corpus:' + name + '/project' for name in ADDITIONS} | catalogue
    if not set(selected) <= eligible:
        message = 'An input capture may select only an existing declared fixed-point witness'
        raise ValueError(message)
    for identity, row in previous.items():
        if selected and identity not in selected:
            continue
        if 'single-crystal' not in identity and '/sc-neut-' not in identity:
            continue
        kind, relative = identity.split(':', 1)
        folder = (ROOT if kind == 'repo' else ROOT / 'build/crysta-src/tests/fitting') / relative
        cases[identity] = {'before': row, 'after': {'input_sha256': hashes(folder)}}
    for name in ADDITIONS:
        identity = 'corpus:' + name + '/project'
        if selected and identity not in selected:
            continue
        folder = ROOT / 'build/crysta-src/tests/fitting' / name / 'project'
        if identity in previous or identity in baseline['cases']:
            raise ValueError('An added input cannot replace a historical witness')
        cases[identity] = {'before': None, 'after': {'input_sha256': hashes(folder)}}
    for identity in sorted(catalogue):
        if selected and identity not in selected:
            continue
        if identity in previous or identity in baseline['cases']:
            raise ValueError('A catalogue addition cannot replace a historical witness')
        folder = ROOT / identity.removeprefix('repo:')
        cases[identity] = {'before': None, 'after': {'input_sha256': reference_hashes(folder)}}
    record = {
        **prior,
        'claim': 'REGRESSION PIN: committed input bytes, with the historical witness retained; '
        'second-save equality is the serialization invariant.',
        'cases': cases,
        'catalogue_identity_aliases': baseline.get('catalogue_identity_aliases', {}),
    }
    (FOLDER / 'input-transitions.json').write_text(
        json.dumps(record, indent=2, sort_keys=True) + '\n'
    )


def record_reviewed_inputs(selected):
    destination = FOLDER / 'input-transitions.json'
    record = json.loads(destination.read_text())
    reviewed = record['reviewed_edits']
    for case in selected:
        if case in reviewed or case not in record['introduced']:
            raise ValueError(f'{case} must have an unmodified admitted input witness')
        kind, relative = case.split(':', 1)
        source = (ROOT if kind == 'repo' else ROOT / 'build/crysta-src/tests/fitting') / relative
        retake = example_starts.receipt()['projects'].get(case)
        if retake is None:
            before = record['introduced'][case]['input_sha256']
            after = reference_hashes(source, historical_banks=True)
        else:
            before = retake['after']
            after = example_starts.project_hashes(source)
        if not before.keys() <= after.keys() or before == after:
            raise ValueError(f'{case} must change bytes or add files, retaining every prior file')
        reviewed[case] = {
            'files': {
                name: {'before': before.get(name), 'after': digest}
                for name, digest in after.items()
                if digest != before.get(name)
            }
        }
    destination.write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument('--case', action='append', default=[])
    selection.add_argument('--reviewed-input', action='append', default=[])
    args = parser.parse_args()
    if args.reviewed_input:
        record_reviewed_inputs(args.reviewed_input)
    else:
        main(args.case)
