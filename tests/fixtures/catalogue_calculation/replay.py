"""Record CLI forward-calculation regression pins on a frozen build."""

from __future__ import annotations

import argparse
import contextlib
import hashlib
import io
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from edi import __main__ as cli

from tests.fixtures.metadata_transition import yap_padding
from tests.fixtures.rank_deficiency.catalogue import CERIA, materialize
from tools.checks.cli_projects import ROOT, archived
from tools.ci.crysta_sdk import pinned
from tools.testing.project_fixtures import FIXTURES, fixture_manifest

PINS = Path(__file__).with_name('patterns.json')
HEIDI = 'sc-neut-cwl_cosio-heidi'
# Recorded before the CeO2 standard was joined by its sample, sucrose got another start, YAP listed
# its unmeasured points and the CoSiO crystal named the order of its experiments.
CHANGED = {CERIA, HEIDI, 'pd-neut-cwl_yap-spodi_3k', 'pd-xray-cwl_sucrose-11bm'}

# Points the detector did not measure, written with intensity -1 and uncertainty 0. They were left
# out when the pattern was recorded and are now kept without weight.
UNMEASURED = {'pd-xray-cwl_latp-bm01_scan': 195}


def entries():
    return [row['id'] for row in fixture_manifest()['cli'] if row['executing']]


def _digest(values):
    # The CLI's machine report publishes ten significant digits.
    encoded = '\n'.join(format(value, '.10g') for value in values).encode('ascii')
    return hashlib.sha256(encoded).hexdigest()


def calculate(name):
    """Run the actual CLI and record each bank's ordered calculated intensities."""
    case = ROOT / FIXTURES / name
    if name not in CHANGED:
        return calculated(name, case / ('project.h5' if archived(case) else 'project'))
    with TemporaryDirectory() as scratch:
        return calculated(name, earlier_example(Path(scratch) / 'project', name))


def earlier_example(root, name):
    """The example as it was when its pattern was recorded."""
    materialize(root, {'id': name, 'path': FIXTURES / name / 'project'})
    for path in root.glob('experiments/*.edi'):
        path.write_bytes(yap_padding.previous_bytes(path.read_bytes()))
    if name == HEIDI:
        project = root / 'project.edi'
        before, order, _ = project.read_bytes().partition(b'\nloop_\n_project_experiment.id\n')
        assert order, 'The CoSiO crystal names the order of its three experiments'
        project.write_bytes(before)
    return root


def measured_values(name, data):
    """The calculated intensities at the points the detector measured."""
    points = list(
        zip(data.intensity_calc, data.intensity_meas, data.intensity_meas_su, strict=True)
    )
    values = [calc for calc, meas, su in points if (meas, su) != (-1, 0)]
    if len(points) - len(values) != UNMEASURED[name]:
        raise ValueError(f'{name}: {len(points) - len(values)} points are marked as not measured')
    return values


def calculated(name, project_path):
    report = io.StringIO()
    banks = []
    real_calc = cli._calc

    def observe(args, project, blocks, *rest):
        status = real_calc(args, project, blocks, *rest)
        for block in blocks:
            values = (
                block.refln.intensity_calc if block.data is None else block.data.intensity_calc
            )
            if name in UNMEASURED:
                values = measured_values(name, block.data)
            banks.append({
                'name': block.name,
                'points': len(values),
                'intensities': _digest(values),
            })
        return status

    argv = ['calc', str(project_path), '--dry', '--report', 'machine', '--threads', '1']
    with patch.object(cli, '_calc', observe), contextlib.redirect_stdout(report):
        status = cli.main(argv)
    if status != 0:
        raise ValueError(f'{name}: CLI calc exited {status}')
    record = dict(line.split('=', 1) for line in report.getvalue().splitlines() if '=' in line)
    points = int(record['n_points'])
    if points <= 0 or points != sum(bank['points'] for bank in banks) + UNMEASURED.get(name, 0):
        raise ValueError(f'{name}: CLI point count does not account for every calculated bank')
    return {'checksum': record['checksum'], 'banks': banks}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--edi-sha', required=True)
    parser.add_argument('--crysta-sha', required=True)
    parser.add_argument('--output', type=Path, default=PINS)
    args = parser.parse_args()
    native = cli._native
    linked_sha = Path(native.__file__).resolve().parents[2] / '.crysta-linked-sha'
    if (
        native.__build_commit__ != args.edi_sha
        or linked_sha.read_text().strip() != args.crysta_sha
    ):
        parser.error('the loaded extension does not match the requested frozen build')
    if pinned((ROOT / 'pixi.toml').read_text()) != args.crysta_sha:
        parser.error('the catalogue checkout declares a different SDK pin')

    cases = {}
    failed = []
    for name in entries():
        try:
            cases[name] = calculate(name)
        except (KeyError, OSError, RuntimeError, SystemExit, ValueError) as error:
            failed.append(name)
            print(f'REFUSED {name}: {error}', flush=True)
        else:
            print(f'CALCULATED {name}', flush=True)
    document = {'edi': args.edi_sha, 'crysta': args.crysta_sha, 'patterns': cases}
    if not failed:
        args.output.write_text(json.dumps(document, indent=2, sort_keys=True) + '\n')
    return bool(failed)


if __name__ == '__main__':
    raise SystemExit(main())
