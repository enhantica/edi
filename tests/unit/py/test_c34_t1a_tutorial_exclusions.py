""": tutorial ports are durable, visible, and honestly execution-disabled."""

from __future__ import annotations

import json
import os
import runpy
import shlex
import shutil
import subprocess
import sys
import tomllib
from collections.abc import Iterator
from pathlib import Path

import pytest
import yaml

from tests.fixtures.example_catalogue.current_selection import (
    CERIA_ROUND_ROBIN,
    CERIA_ROUND_ROBIN_SAMPLE,
    LAMN_3T2,
)
from tests.fixtures.example_catalogue.tutorial_assets import assets
from tests.fixtures.example_catalogue.tutorial_identity import assert_case_downloads
from tests.fixtures.example_catalogue.tutorial_identity_cases import (
    INVALID_DOWNLOADS,
    VALID_DOWNLOADS,
)
from tests.fixtures.tutorial_cases.install_cell import INSTALL_CELL

ROOT = Path(__file__).resolve().parents[3]
TUTORIALS = ROOT / 'docs/user/tutorials'
DECLARATION = TUTORIALS / 'execution-exclusions.yml'
CHECKER = ROOT / 'tools/checks/tutorial_execution_exclusions.py'
EXPECTED = {
    'pd-neut-cwl_lbco_simulation': 'tutorial-runner',
    'sc-neut-cwl_tb2ti2o7-heidi_simulation': 'tutorial-runner',
    'pd-neut-cwl_lbco-hrpt': 'tutorial-runner',
    'pd-neut-cwl_hs-hrpt': 'tutorial-runner',
    'pd-neut-cwl_cosio-d20': 'tutorial-runner',
    'pd-neut-cwl_cosio-d20_2k': 'tutorial-runner',
    'pd-neut-cwl_nio-d20_synthetic': 'tutorial-runner',
    LAMN_3T2: 'tutorial-runner',
    'pd-neut-cwl_ho2banio5-d1b': 'tutorial-runner',
    'pd-neut-cwl_lmo-echidna': 'tutorial-runner',
    'pd-neut-cwl_y2o3-spodi': 'tutorial-runner',
    'pd-neut-cwl_yalo3-al2o3-spodi': 'tutorial-runner',
    'pd-neut-tof_si-sepd': 'tutorial-runner',
    'pd-neut-tof_cecoal-polaris': 'tutorial-runner',
    'pd-neut-tof_ceo2-pearl': 'tutorial-runner',
    'pd-neut-tof_lbco-si-mcstas': 'tutorial-runner',
    'pd-neut-tof_ncaf-wish': 'tutorial-runner',
    'pd-neut-tof_ferrite-austenite-beer': 'tutorial-runner',
    'pd-xray-cwl_pbso4-lab': 'tutorial-runner',
    CERIA_ROUND_ROBIN: 'tutorial-runner',
    CERIA_ROUND_ROBIN_SAMPLE: 'tutorial-runner',
    'pd-xray-cwl_lam7o3-p021': 'tutorial-runner',
    'pd-neut-xray-cwl_pbso4-d1a-lab': 'tutorial-runner',
    'pd-neut-cwl_cosio-d20_scan-213f': 'sequential-scan-tutorial',
    'pd-xray-cwl_latp-bm01_scan': 'sequential-scan-tutorial',
    'sc-neut-cwl_tb2ti2o7-heidi': 'tutorial-runner',
    'sc-neut-cwl_pr2nio4-5c2': 'tutorial-runner',
    'sc-neut-tof_taurine-senju': 'tutorial-runner',
    'sc-neut-cwl_cosio-heidi': 'tutorial-runner',
}


def assert_downloaded_notebook(stem, text):
    # ADR-0075: portable generated notebooks fetch their own case; CI exclusions
    # still govern execution, while the obsolete local-path warning is removed.
    document = json.loads(text)
    code = '\n'.join(
        ''.join(cell['source']) for cell in document['cells'] if cell['cell_type'] == 'code'
    )
    assert_case_downloads(stem, code, ROOT)
    assert 'This tutorial is not run' not in text, (
        'A portable downloaded notebook must not retain the obsolete local-project warning'
    )


@pytest.mark.parametrize('source', INVALID_DOWNLOADS.values(), ids=INVALID_DOWNLOADS)
def test_portable_notebook_refuses_a_download_that_does_not_supply_the_load(source):
    for prefix in ('', INSTALL_CELL):
        notebook = json.dumps({'cells': [{'cell_type': 'code', 'source': [prefix + source]}]})
        with pytest.raises(AssertionError, match=r'download|assignment'):
            assert_downloaded_notebook('right', notebook)


@pytest.mark.parametrize('source', VALID_DOWNLOADS.values(), ids=VALID_DOWNLOADS)
def test_portable_notebook_accepts_its_adjacent_unmodified_download(source):
    for prefix in ('', INSTALL_CELL):
        notebook = json.dumps({'cells': [{'cell_type': 'code', 'source': [prefix + source]}]})
        assert_downloaded_notebook('right', notebook)


ASSET_BUILD = """project = edi.Project(name='right')
path = edi.download_data('right-structure', destination='data')
project.structures.add_from_cif_path(path)
data_paths = {'300k': edi.download_data('right-data', destination='data')}
for temperature, datum in data_paths.items():
    project.experiments.add_from_data_path(name=temperature, data_path=datum)
"""


@pytest.mark.parametrize(
    'damage',
    [
        'wrong-path',
        'reassignment',
        'unused',
        'detached-dict',
        'dict-write',
        'duplicate-key',
        'unreached',
        'wrong-loop',
        'keyword-unpack',
        'late-project',
    ],
)
def test_model_building_asset_observer_refuses_disconnected_downloads(damage):
    assert assets(INSTALL_CELL + ASSET_BUILD) == ['right-structure', 'right-data'], (
        'Model building asset observer refuses disconnected downloads.'
    )
    changes = {
        'wrong-path': ('add_from_cif_path(path)', 'add_from_cif_path(other)'),
        'reassignment': ('project.structures', "path = 'wrong'\nproject.structures"),
        'unused': ('project.structures.add_from_cif_path(path)', 'print(path)'),
        'detached-dict': ('for temperature', 'print(data_paths)\nfor temperature'),
        'dict-write': ('for temperature', "data_paths['300k'] = 'wrong'\nfor temperature"),
        'duplicate-key': ("{'300k':", "{'300k': 'wrong', '300k':"),
        'unreached': ('name=temperature', 'name=temperature'),
        'wrong-loop': ('in data_paths.items()', 'in other.items()'),
        'keyword-unpack': ('data_path=datum)', 'data_path=datum, **options)'),
        'late-project': ("project = edi.Project(name='right')\n", ''),
    }
    before, after = changes[damage]
    broken = ASSET_BUILD.replace(before, after)
    if damage == 'unreached':
        broken += "def unused():\n    return edi.download_data('wrong')\n"
    if damage == 'late-project':
        broken += "project = edi.Project(name='right')\n"
    with pytest.raises(AssertionError):
        assets(INSTALL_CELL + broken)


def _walk(value: object) -> Iterator[object]:
    yield value
    if isinstance(value, dict):
        for child in value.values():
            yield from _walk(child)
    elif isinstance(value, list):
        for child in value:
            yield from _walk(child)


def _entries(document: object) -> dict[str, dict[str, object]]:
    entries: dict[str, dict[str, object]] = {}
    for value in _walk(document):
        if not isinstance(value, dict) or 'unblocked_by' not in value:
            continue
        path_values = [
            candidate
            for candidate in value.values()
            if isinstance(candidate, str)
            and Path(candidate).stem in EXPECTED
            and Path(candidate).suffix in {'.py', '.ipynb'}
        ]
        assert len(path_values) == 1, (
            f' every execution-exclusion row must identify exactly one tutorial path; row={value}'
        )
        entries[Path(path_values[0]).stem] = value
    return entries


def _task_command(tasks: object, name: str) -> str:
    row = tasks.get(name) if isinstance(tasks, dict) else None
    if isinstance(row, str):
        return row
    if not isinstance(row, dict):
        return ''
    command = row.get('cmd', '')
    if isinstance(command, list):
        return shlex.join(str(item) for item in command)
    return command if isinstance(command, str) else ''


def _run(checkout: Path) -> subprocess.CompletedProcess[str]:
    checker = checkout / CHECKER.relative_to(ROOT)
    return subprocess.run(
        [sys.executable, os.fspath(checker)],
        cwd=checkout,
        text=True,
        capture_output=True,
        check=False,
        timeout=30,
    )


def _gate_checkout(base: Path) -> Path:
    assert CHECKER.is_file(), (
        ' requires tools/checks/tutorial_execution_exclusions.py to make exclusions expire'
    )
    checkout = base / 'edi'
    shutil.copytree(ROOT / 'tools/checks', checkout / 'tools/checks')
    shutil.copytree(TUTORIALS, checkout / TUTORIALS.relative_to(ROOT))
    shutil.copy2(ROOT / 'pixi.toml', checkout / 'pixi.toml')
    return checkout


def test_c34_t1a_all_five_ports_and_derived_notebooks_are_committed() -> None:
    assert (TUTORIALS / 'index.md').is_file(), (
        ' tutorials need a docs/user/tutorials landing page for directory auto-navigation'
    )
    for stem in EXPECTED:
        for suffix in ('.py', '.ipynb'):
            path = TUTORIALS / f'{stem}{suffix}'
            assert path.is_file(), f' must commit tutorial port {path.relative_to(ROOT)}'


def check_c34_t1a_exclusion_declaration_is_exact_and_each_notebook_names_its_unblocker() -> None:
    assert DECLARATION.is_file(), (
        ' execution-disabled tutorials require a committed, enumerated declaration'
    )
    entries = _entries(yaml.safe_load(DECLARATION.read_text(encoding='utf-8')))
    assert set(entries) == set(EXPECTED), (
        'Execution exclusions must enumerate the independent catalogue selection; '
        f'observed={sorted(entries)}'
    )
    for stem, task in EXPECTED.items():
        assert entries[stem].get('unblocked_by') == task, (
            f' exclusion for {stem} must expire when {task} closes'
        )
        source = (TUTORIALS / f'{stem}.py').read_text(encoding='utf-8')
        notebook = (TUTORIALS / f'{stem}.ipynb').read_text(encoding='utf-8')
        assert_downloaded_notebook(
            stem, json.dumps({'cells': [{'cell_type': 'code', 'source': [source]}]})
        )
        assert_downloaded_notebook(stem, notebook)


def check_c34_t1a_ports_replace_deferred_switches_and_delete_only_max_workers() -> None:
    for stem in EXPECTED:
        source_path = TUTORIALS / f'{stem}.py'
        notebook_path = TUTORIALS / f'{stem}.ipynb'
        source = source_path.read_text(encoding='utf-8')
        notebook_text = notebook_path.read_text(encoding='utf-8')
        assert_downloaded_notebook(
            stem, json.dumps({'cells': [{'cell_type': 'code', 'source': [source]}]})
        )
        assert_downloaded_notebook(stem, notebook_text)
        assert 'max_workers' not in source and 'max_workers' not in notebook_text, (
            f' {stem} must delete max_workers without leaving a placeholder'
        )


def check_c34_t1a_notebooks_are_stripped_and_execution_disabled(tmp_path: Path) -> None:
    pixi = tomllib.loads((ROOT / 'pixi.toml').read_text(encoding='utf-8'))
    tasks = pixi.get('tasks', {})
    for task in ('notebook-tests', 'notebook-exec-ci'):
        command = _task_command(tasks, task)
        assert 'docs/user/tutorials' not in command, (
            f' execution-disabled tutorials must stay outside {task}'
        )
        assert 'docs/dev/verification' in command, (
            f' fixture requires {task} to retain its explicit verification-only scope'
        )
    assert 'docs/user/tutorials' in _task_command(tasks, 'notebook-strip'), (
        'Tutorial rendering must strip every generated notebook'
    )
    assert 'python website/prepare_notebooks.py' in _task_command(tasks, 'notebook-convert'), (
        'Tutorial conversion must run the declared portable-notebook generator'
    )
    generator = runpy.run_path(str(ROOT / 'website/prepare_notebooks.py'))
    witness = tmp_path / 'independent-case.py'
    witness.write_text(
        "# %%\nimport edi\nproject = edi.Project.load('../cli/independent-case/project')\n"
    )
    notebook = generator['notebook_from_source'](witness)
    assert_downloaded_notebook('independent-case', json.dumps(notebook))

    for stem in EXPECTED:
        document = json.loads((TUTORIALS / f'{stem}.ipynb').read_text(encoding='utf-8'))
        cells = document.get('cells', []) if isinstance(document, dict) else []
        assert cells, f' derived notebook {stem} must contain its ported cells'
        for cell in cells:
            if isinstance(cell, dict) and cell.get('cell_type') == 'code':
                assert cell.get('execution_count') is None, (
                    f' execution-disabled notebook {stem} must have no execution count'
                )
                assert cell.get('outputs') == [], (
                    f' execution-disabled notebook {stem} must commit no outputs'
                )


def test_c34_t1a_exclusion_checker_is_wired_into_both_verify_chains() -> None:
    pixi = (ROOT / 'pixi.toml').read_text(encoding='utf-8')
    assert 'tutorial-execution-exclusions' in pixi or 'tutorial_execution_exclusions.py' in pixi, (
        ' tutorial exclusion checker must have a named pixi task or direct invocation'
    )
    for task in ('verify-quick', 'verify-full'):
        start = pixi.find(f'{task} =')
        assert start >= 0, f' fixture must resolve the existing {task} task'
        end = pixi.find('\n', start)
        declaration = pixi[start : end if end >= 0 else len(pixi)]
        assert 'tutorial' in declaration, (
            f' tutorial exclusion checker must run in {task}, not remain optional'
        )


def check_c34_t1a_exclusion_gate_rehearses_each_local_red_and_a_clean_checkout(
    tmp_path: Path,
) -> None:
    baseline = _gate_checkout(tmp_path / 'baseline')
    control = _run(baseline)
    assert control.returncode == 0, (
        ' tutorial exclusion gate must be green from edi committed inputs alone; '
        f'output={control.stdout}{control.stderr}'
    )

    unlisted = tmp_path / 'unlisted'
    shutil.copytree(baseline, unlisted)
    (unlisted / TUTORIALS.relative_to(ROOT) / 'c34-unlisted.py').write_text(
        '# %%\nprint("unlisted")\n', encoding='utf-8'
    )
    result = _run(unlisted)
    assert result.returncode != 0, (
        ' local red (a) must reject an unexecuted tutorial source absent from the declaration'
    )

    missing = tmp_path / 'missing'
    shutil.copytree(baseline, missing)
    absent = missing / TUTORIALS.relative_to(ROOT) / f'{next(iter(EXPECTED))}.ipynb'
    absent.unlink()
    result = _run(missing)
    assert result.returncode != 0, (
        ' local red (b) must reject a declared notebook that does not exist'
    )

    executed = tmp_path / 'executed'
    shutil.copytree(baseline, executed)
    pixi_path = executed / 'pixi.toml'
    pixi_text = pixi_path.read_text(encoding='utf-8')
    assert 'docs/dev/verification/' in pixi_text, (
        ' red-(c) fixture must reach an existing nbmake scope before mutating it'
    )
    pixi_path.write_text(
        pixi_text.replace('docs/dev/verification/', 'docs/user/tutorials/', 1),
        encoding='utf-8',
    )
    result = _run(executed)
    assert result.returncode != 0, (
        ' local red (c) must reject a listed notebook that an nbmake task executes'
    )


@pytest.mark.parametrize(
    'damage',
    [
        'unchanged',
        'wrong-archive',
        'wrong-extract-owner',
        'wrong-directory',
        'escaping-path',
        'reassigned',
        'typed-folder',
        'other-project',
        'not-saved-yet',
    ],
)
def test_scan_archive_observer_keeps_download_extraction_and_scan_directory_connected(damage):
    source = """project = edi.Project(name='right')
project.save_as('right')
scan_path = edi.download_data('right-scan', destination='data')
with zipfile.ZipFile(scan_path) as archive:
    archive.extractall(project.location / 'experiments/scan')
project.analysis.sequential_fit.data_dir = 'experiments/scan'
"""
    changes = {
        'unchanged': ('right-scan', 'right-scan'),
        'wrong-archive': ('ZipFile(scan_path)', 'ZipFile(other)'),
        'wrong-extract-owner': ('archive.extractall', 'other.extractall'),
        'wrong-directory': ("data_dir = 'experiments/scan'", "data_dir = 'experiments/other'"),
        'escaping-path': ("/ 'experiments/scan'", "/ '../experiments/scan'"),
        'reassigned': ('with zipfile', "scan_path = 'wrong'\nwith zipfile"),
        'typed-folder': ("project.location / 'experiments/scan'", "'right/experiments/scan'"),
        'other-project': ('project.location', 'other.location'),
        'not-saved-yet': ("project.save_as('right')\n", ''),
    }
    before, after = changes[damage]
    if damage == 'unchanged':
        assert assets(source) == ['right-scan'], (
            'A real adjacent scan archive supplies its exact fit directory'
        )
    else:
        with pytest.raises(AssertionError):
            assets(source.replace(before, after))
