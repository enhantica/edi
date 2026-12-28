# SPDX-License-Identifier: BSD-3-Clause
"""Read the physical destination for the 86 macOS record-publication failures."""

import argparse
import concurrent.futures
import hashlib
import io
import json
import os
import subprocess
import tempfile
import zipfile
from pathlib import Path

import gemmi

from tests.system.py import test_preserved_project_record_publication as record_test
from tests.system.py import test_save_policy_continuations as policy

DESCRIPTION = 'Independently authored live save description'
FRESH_ROUTES = (
    'save-as',
    'fresh-folder',
    'existing-folder',
    'fresh-zip',
    'existing-zip',
    'fresh-copy-folder',
    'existing-copy-folder',
    'fresh-copy-zip',
    'existing-copy-zip',
    'assistant-folder',
    'assistant-zip',
    'assistant-copy-folder',
    'assistant-copy-zip',
)
FIRST = ('scalar', 'unchanged', 'pre-core', 'save')
CASES = [
    (spelling, mutation, phase, route)
    for spelling in ('scalar', 'literal')
    for phase in ('pre-core', 'copy')
    for mutation in ('unchanged', 'same-size')
    for route in (*FRESH_ROUTES, 'save', 'save-archive')
    if mutation == 'unchanged' or (phase == 'copy' and route in FRESH_ROUTES)
]


def actual_record(path):
    """Use Python's filesystem and ZIP readers, several layers below the observation receipt."""
    if not path.is_file():
        if path.exists():
            raise RuntimeError(f'The destination exists with the wrong type: {path.name}')
        return None, None
    data = path.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    if path.suffix != '.zip':
        return sha, data.decode('utf-8')
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        names = [name for name in archive.namelist() if Path(name).name == 'project.edi']
        if len(names) != 1:
            raise RuntimeError(f'The archive has {len(names)} project.edi records')
        return sha, archive.read(names[0]).decode('utf-8')


def destination_receipt(row, root):
    proof = row['destinationProof']
    path = Path(proof['file']).resolve()
    if not path.is_relative_to(root):
        raise RuntimeError('The observer destination is outside the case scratch directory')
    after, text = actual_record(path)
    carried = False
    description = ''
    if text is not None:
        block = gemmi.cif.read_string('data_destination\n' + text).sole_block()
        description = gemmi.cif.as_string(block.find_value('_metadata.description') or '')
        carried = record_test.carried(text) == record_test.carried(row['recordBefore'])
    changed = after != proof['before']
    refused = row['refused'] or bool(proof['errorAfterWait'])
    replanned = row['replanned'] or proof['questionsAfterWait'] > 1
    if changed and carried and description == DESCRIPTION:
        result = 'saved-with-refusal' if refused or replanned else 'saved'
    elif not changed and (refused or replanned):
        result = 'refused' if refused else 'replanned'
    elif proof['pendingAfterWait']:
        result = 'still-pending'
    else:
        result = 'wrong-destination-content' if changed else 'no-write-or-refusal'
    return {
        'result': result,
        'shaBefore': proof['before'],
        'shaAtOriginalSample': proof['atSample'],
        'shaAfter': after,
        'carried': carried,
        'newDescription': description == DESCRIPTION,
        'pendingAtSample': proof['pendingAtSample'],
        'pendingAfterWait': proof['pendingAfterWait'],
        'settled': proof['settled'],
        'pathAlias': proof['pathAlias'],
        'observerCommitted': row['committed'],
        'observerPublications': len(row['recordPublications']),
        'observerFrontier': row['frontier'],
        'boundaries': row['boundaries'],
        'refusal': proof['errorAfterWait'] or row['error'],
    }


def run_case(binary, root, case, *, raw=False):
    spelling, mutation, phase, route = case
    name = '-'.join(case)
    scratch = root / name
    scratch.mkdir()
    row = policy.observe(
        binary, scratch, f'sealed-publication/{route}/{phase}/{mutation}/{spelling}/project-record'
    )
    if raw:
        print(json.dumps({'case': name, 'raw': row}), flush=True)
    if not row['injected'] or row['role'] != 'project-record':
        raise RuntimeError(f'{name} missed the original injection boundary')
    receipt = destination_receipt(row, root)
    print(json.dumps({'case': name, **receipt}), flush=True)
    return receipt['result']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('probe', type=Path)
    args = parser.parse_args()
    binary = str(args.probe.resolve(strict=True))
    if len(set(CASES)) != 86 or FIRST not in CASES:
        raise RuntimeError('The matrix must match the failed Mac record rows')
    with tempfile.TemporaryDirectory(prefix='edi-record-proof-') as directory:
        root = Path(directory).resolve()
        os.environ['TMPDIR'] = str(root)
        os.environ['EDI_RECORD_DESTINATION_PROOF'] = '1'
        results = [run_case(binary, root, FIRST, raw=True)]
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as executor:
            pending = {
                executor.submit(run_case, binary, root, case): case
                for case in CASES
                if case != FIRST
            }
            for future in concurrent.futures.as_completed(pending):
                try:
                    results.append(future.result())
                except (
                    AssertionError,
                    OSError,
                    RuntimeError,
                    ValueError,
                    subprocess.TimeoutExpired,
                    zipfile.BadZipFile,
                ) as error:
                    print(
                        json.dumps({'case': '-'.join(pending[future]), 'error': str(error)}),
                        flush=True,
                    )
                    results.append('proof-error')
    summary = {outcome: results.count(outcome) for outcome in sorted(set(results))}
    print(json.dumps({'results': summary}), flush=True)
    return int(any(outcome not in {'saved', 'refused', 'replanned'} for outcome in results))


if __name__ == '__main__':
    raise SystemExit(main())
