""": every executing CLI variant uses declared conditions and its old pins.

Audit real subprocess launches and the project bytes present at the launch boundary.
The numerical authority remains each committed expected.json and its reference/pin labels.
"""

from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

from tests.fixtures.flat_ends import flat_end
from tests.fixtures.online_links.hdf5 import archived_project_bytes
from tests.fixtures.powder_calculation import (
    PAWLEY_EXAMPLE,
    PAWLEY_TEST_ANALYSIS,
    use_pawley_test_stop,
)

ROOT = Path(__file__).resolve().parents[3]
CLI = ROOT / 'tests/fixtures/projects'
SEEDS = (
    'pd-neut-tof_si-sepd_start-2',
    'pd-neut-tof_si-sepd_start-5',
    'pd-neut-tof_ncaf-wish-2bank_start-3',
)
PROJECTS = [
    row['id']
    for row in yaml.safe_load((CLI / 'projects.yml').read_text())['projects']
    if row['executing'] or row['id'] in SEEDS
]


def project_source(case):
    archive = case / 'project.h5'
    return archive if archive.is_file() else case / 'project'


def project_payload(project):
    if project.is_file():
        return archived_project_bytes(project)
    return {
        path.relative_to(project).as_posix(): path.read_bytes() for path in project.rglob('*.edi')
    }


def experiment_texts(inputs):
    return {
        name.removeprefix('experiments/'): data.decode()
        for name, data in inputs.items()
        if Path(name).parent.as_posix() == 'experiments'
    }


AUDITED = """
import hashlib, json, pathlib, runpy, sys
from tests.system.py.test_c34_t24_cli_variants import experiment_texts, project_payload
log, runner, root, project_id = sys.argv[1:]
sys.argv = [runner, '--root', root, '--project', project_id]
def audit(event, arguments):
    if event != 'subprocess.Popen':
        return
    argv = arguments[1]
    if isinstance(argv, (list, tuple)) and len(argv) > 3 and argv[3] in {'fit', 'calc'}:
        project = pathlib.Path(argv[4])
        inputs = project_payload(project)
        entry = dict(argv=list(argv), analysis=inputs['analysis/analysis.edi'].decode(),
                     experiments=experiment_texts(inputs))
        if project.is_file():
            entry['archive_digests'] = {
                name: hashlib.sha256(data).hexdigest() for name, data in inputs.items()
            }
        elif 'structures/cosio.edi' in inputs:
            entry['cosio_structure'] = inputs['structures/cosio.edi'].decode()
        with open(log, 'a') as stream:
            stream.write(json.dumps(entry) + '\\n')
sys.addaudithook(audit)
runpy.run_path(runner, run_name='__main__')
"""


# A transport-only control: visit the complete original manifest without fitting.
# The intentionally incomplete record CANNOT satisfy numerical pins. Real numerical
# agreement is proved separately for every unchanged pinned variant below.
TRANSPORT_AUDITED = AUDITED.replace(
    'sys.addaudithook(audit)',
    """import subprocess, types
real_run = subprocess.run
def transport(argv, **kwargs):
    if list(argv[:3]) != [sys.executable, '-m', 'edi'] or argv[3] not in {'fit', 'calc'}:
        return real_run(argv, **kwargs)
    audit('subprocess.Popen', (None, argv))
    return types.SimpleNamespace(returncode=0, stdout='status=done\\n', stderr='')
subprocess.run = transport""",
)


def run_project(
    tmp_path,
    project_id,
    *,
    corrupt=False,
    corrupt_status=False,
    variant_index=None,
    transport_only=False,
):
    target = tmp_path / 'docs/user/cli' / project_id
    shutil.copytree(CLI / project_id, target)
    expected_path = target / 'expected.json'
    expected = json.loads(expected_path.read_text())
    if variant_index is not None:
        units = []
        if 'quantities' in expected:
            units.append({'quantities': expected['quantities']})
        units.extend(
            {'variants': {name: block}} for name, block in expected.get('variants', {}).items()
        )
        if 'edi' in expected:
            units.append({'edi': expected['edi']})
        if 'calc' in expected:
            units.append({'calc': expected['calc']})
        expected = {
            **{
                k: v
                for k, v in expected.items()
                if k not in {'quantities', 'variants', 'edi', 'calc'}
            },
            **units[variant_index],
        }
        if 'quantities' in expected:
            expected['quantities'] = flat_end(project_id, expected['quantities'])
        expected_path.write_text(json.dumps(expected))
        if project_id == PAWLEY_EXAMPLE:
            use_pawley_test_stop(target / 'project')
    if corrupt_status:
        assert expected['variants']['asymmetry-off']['status'] == 'done', (
            'The status control must begin with the pinned converged LATP fit'
        )
        expected['variants']['asymmetry-off']['status'] = 'max_iter'
        expected_path.write_text(json.dumps(expected))
    if corrupt:
        blocks = list(expected.get('variants', {}).values())
        assert len(blocks) > 1, ' escape control must reach a later non-default variant'
        blocks[-1]['quantities']['rwp']['value'] = 1e50
        expected_path.write_text(json.dumps(expected))
    (target.parent / 'projects.yml').write_text(
        yaml.safe_dump({'schema': 1, 'projects': [{'id': project_id, 'executing': True}]})
    )
    source = project_source(target)
    before = source.read_bytes() if source.is_file() else project_payload(source)
    log = tmp_path / 'launches.jsonl'
    env = {**os.environ, 'OMP_NUM_THREADS': '1', 'OPENBLAS_NUM_THREADS': '1'}
    if project_id == PAWLEY_EXAMPLE and variant_index is not None:
        env.update(
            OMP_NUM_THREADS=str(min(os.cpu_count() or 1, 4)),
            OMP_WAIT_POLICY='PASSIVE',
            GOMP_SPINCOUNT='200000',
        )
    result = subprocess.run(
        [
            sys.executable,
            '-c',
            TRANSPORT_AUDITED if transport_only else AUDITED,
            str(log),
            str(ROOT / 'tools/checks/cli_projects.py'),
            str(tmp_path),
            project_id,
        ],
        cwd=ROOT,
        env=env,
        capture_output=True,
        text=True,
        timeout=120,
        check=False,
    )
    assert log.is_file(), ' CLI runner must reach the child-fit boundary: ' + result.stderr
    # The runner reads the scan files of the copied case it is given.
    calls = [
        {**json.loads(line), 'scan': str(target / 'scan')} for line in log.read_text().splitlines()
    ]
    after = source.read_bytes() if source.is_file() else project_payload(source)
    assert after == before, (
        'The named source project must be identical before and after the variant runs'
    )
    return result, calls, expected


def declared(text, field):
    values = [
        line.split(maxsplit=1)[1].strip().strip('"')
        for line in text.splitlines()
        if line.startswith(f'_minimizer.{field} ')
    ]
    assert len(values) == 1, (
        ' launched variant must contain exactly one declared minimizer condition'
    )
    return values[0]


def expected_labels(expected):
    return (
        (['default'] if 'quantities' in expected else [])
        + list(expected.get('variants', {}))
        + (['edi'] if 'edi' in expected else [])
        + (['calc'] if 'calc' in expected else [])
    )


def assert_minimizer_unchanged(call, source):
    assert [line for line in call['analysis'].splitlines() if line.startswith('_minimizer.')] == [
        line
        for line in source['analysis/analysis.edi'].decode().splitlines()
        if line.startswith('_minimizer.')
    ], 'A project variant retains all minimizer conditions, including implicit defaults'


def offline_template(project_id, expected, texts, scan):
    """A template fit of a linked scan reads its file from the case's `scan` folder, which is what
    the data collection publishes for the entry, so the check runs without the network."""
    if expected.get('template') is not True:
        return texts
    link = re.compile(
        r'(?m)^_data_source\.file_name (\S+)\n_data_source\.collection_id '
        + re.escape(project_id)
        + r'-scan-files\n(?:_data_source\.(?:digest|bytes|file_count) \S+\n){3}'
    )

    def local(match):
        path = scan / match[1]
        assert path.is_file(), 'A linked template names a file its case publishes'
        return f'_data_source.file_name {match[1]}\n_data_source.path "{path.as_posix()}"\n'

    return {name: link.sub(local, text) for name, text in texts.items()}


def assert_held_wavelength_variant(experiments, original, selected):
    assert experiments.keys() == original.keys(), (
        'A project variant must retain every original experiment file'
    )
    coefficients = set()
    if selected == 'asymmetry-off':
        coefficients = {
            f'_instrument_profile.asym_{item}'
            for item in ('bb_a0', 'bb_b0', 'bb_a1', 'bb_b1', 'fcj_sl', 'fcj_dl')
        }
    found_asymmetry = held_wavelengths = 0
    for name, text in original.items():
        before = text.splitlines(keepends=True)
        after = experiments[name].splitlines(keepends=True)
        assert len(after) == len(before), 'A project variant retains every experiment line'
        for source_line, launched in zip(before, after, strict=True):
            fields = source_line.split()
            if fields and fields[0] in coefficients:
                found_asymmetry += 1
                assert launched.split() == [fields[0], '0'], (
                    'Declared asymmetry coefficients must be fixed at zero'
                )
            elif fields and fields[0] == '_instrument.setup_wavelength' and '(' in fields[1]:
                held_wavelengths += 1
                assert launched == source_line[: source_line.index('(')] + '\n', (
                    'The comparison holds each originally free wavelength at its start'
                )
            else:
                assert launched == source_line, (
                    'The comparison retains every other experiment line byte for byte'
                )
    if selected == 'asymmetry-off':
        assert found_asymmetry > 0, 'The asymmetry-off control reaches declared coefficients'
    else:
        assert held_wavelengths > 0, 'The wavelength-held control reaches a free wavelength'


def assert_launched_unit(call, selected, expected, project_id):
    assert call['argv'][3] == ('calc' if selected == 'calc' else 'fit'), (
        'Each declared unit must launch calculation or fitting according to its record'
    )
    assert not set(call['argv']) & {
        '--descent',
        '--list-descents',
        '--chi-square-tolerance',
        '--max-iter',
    }, 'Every unit must carry its conditions in project data rather than CLI switches'
    if selected not in {
        'default',
        'edi',
        'calc',
        'asymmetry-off',
        'form-factor-j0',
        'wavelength-held',
    }:
        assert declared(call['analysis'], 'descent') == selected.replace('-', '_'), (
            'Each descent variant must declare its own registered descent'
        )
    source = project_source(CLI / project_id)
    parsed = project_payload(source)
    original = offline_template(project_id, expected, experiment_texts(parsed), Path(call['scan']))
    if source.is_file():
        assert Path(call['argv'][4]).name == source.name and call['archive_digests'] == {
            name: hashlib.sha256(data).hexdigest() for name, data in parsed.items()
        }, 'The archive variant fits the committed project.h5 with every named input intact'
    if selected in {'asymmetry-off', 'wavelength-held'}:
        assert_held_wavelength_variant(call['experiments'], original, selected)
        assert_minimizer_unchanged(call, parsed)
    else:
        assert call['experiments'] == original, (
            'A descent, default or calculation unit must preserve every experiment byte'
        )
    if selected == 'form-factor-j0':
        before = parsed['structures/cosio.edi'].decode()
        assert before.count('Co Co2+ dipole 0()\n') == 1, (
            'The form-factor control starts with the free dipole coefficient'
        )
        assert call['cosio_structure'] == before.replace(
            'Co Co2+ dipole 0()\n', 'Co Co2+ j0 0\n'
        ), 'The j0 variant fixes the unused coefficient and retains every other structure byte'
        assert_minimizer_unchanged(call, parsed)
    if expected.get('template') is True:
        # A scan of several banks fits each point jointly, so its template fit is joint too.
        banks = '_sequential_fit_experiment.' in parsed['analysis/analysis.edi'].decode()
        mode = '_fitting_mode.type ' + ('joint' if banks else 'single')
        assert mode in call['analysis'].splitlines(), (
            'A declared scan template comparison must launch one fit of the template point'
        )
        assert not any(
            line.startswith('_sequential_fit.') for line in call['analysis'].splitlines()
        ), 'A template comparison must remove sequential traversal conditions from its copy'


SLOW_PROJECT = 'pd-neut-cwl_ho2banio5-d1b'
VARIANTS = [
    (project_id, index)
    for project_id in PROJECTS
    for index, _ in enumerate(
        expected_labels(json.loads((CLI / project_id / 'expected.json').read_text()))
    )
]


def check_pinned_variant(tmp_path, project_id, variant_index):
    result, calls, expected = run_project(tmp_path, project_id, variant_index=variant_index)
    assert result.returncode == 0, (
        ' every executing project must reproduce its committed regression pins: '
        + result.stdout
        + result.stderr
    )
    descents = expected_labels(expected)
    assert len(calls) == len(descents), (
        ' runner must execute all pinned variants, including a family without ladder'
    )
    call, selected = calls[0], descents[0]
    assert_launched_unit(call, selected, expected, project_id)
    if project_id == PAWLEY_EXAMPLE:
        assert call['analysis'] == PAWLEY_TEST_ANALYSIS.read_text(), (
            'The real Pawley launch uses the bounded test conditions from the copied project'
        )
    if project_id in SEEDS:
        assert float(declared(call['analysis'], 'chi_square_tolerance')) == 1e-4, (
            ' switched-on seeds must run at their originally pinned tolerance'
        )


@pytest.mark.parametrize(
    ('project_id', 'variant_index'),
    [variant for variant in VARIANTS if variant[0] != SLOW_PROJECT],
)
def test_every_executing_project_runs_every_pinned_variant_from_project_data(
    tmp_path, project_id, variant_index
):
    check_pinned_variant(tmp_path, project_id, variant_index)


@pytest.mark.parametrize('project_id', PROJECTS)
def test_complete_manifest_dispatches_every_declared_variant(tmp_path, project_id):
    result, calls, expected = run_project(tmp_path, project_id, transport_only=True)
    assert result.returncode != 0, (
        ' transport-only records must never masquerade as numerical pin evidence'
    )
    descents = expected_labels(expected)
    assert len(calls) == len(descents), (
        ' complete-manifest traversal must reach every pinned variant'
    )
    for call, selected in zip(calls, descents, strict=True):
        assert_launched_unit(call, selected, expected, project_id)
        if project_id in SEEDS:
            assert float(declared(call['analysis'], 'chi_square_tolerance')) == 1e-4, (
                ' complete-manifest traversal must retain the seed tolerance'
            )


def test_later_variant_corruption_is_not_hidden_by_an_earlier_pass(tmp_path):
    result, calls, expected = run_project(tmp_path, 'pd-neut-cwl_cosio-d20_start-1', corrupt=True)
    assert result.returncode != 0, ' runner must reject drift in a later non-default variant'
    final_variant = next(reversed(expected['variants']))
    assert (
        final_variant in result.stdout + result.stderr and 'rwp' in result.stdout + result.stderr
    ), ' later-variant refusal must name the failing variant and quantity'
    assert len(calls) == len(expected['variants']), (
        ' corruption exercise must actually reach the last variant'
    )


def test_project_variant_terminal_status_is_enforced(tmp_path):
    result, calls, expected = run_project(
        tmp_path, 'pd-xray-cwl_latp-bm01_scan', variant_index=1, corrupt_status=True
    )
    assert result.returncode != 0, (
        'A numerically agreeing fit must still refuse the wrong terminal status'
    )
    assert "asymmetry-off: status='done', expected max_iter" in result.stdout + result.stderr, (
        'The runner reports the actual convergence instead of the corrupted expected status'
    )
    assert len(calls) == 1, 'The status control must reach the real asymmetry-off template fit'
    assert_launched_unit(calls[0], 'asymmetry-off', expected, 'pd-xray-cwl_latp-bm01_scan')
