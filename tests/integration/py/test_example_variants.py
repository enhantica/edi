# SPDX-License-Identifier: BSD-3-Clause
"""The example registry distinguishes shared measurements and preserves the saved fits."""

import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest
import yaml

from tests.fixtures.example_catalogue.current_selection import (
    CERIA_ROUND_ROBIN,
    CERIA_ROUND_ROBIN_SAMPLE,
    LE_BAIL_APP,
    PAWLEY_APP,
)
from tests.fixtures.example_catalogue.fit_regression import (
    PINS,
    REGISTRY,
    ROOT,
    project_digest,
    result_digest,
)
from tools.checks.example_catalogue import check
from tools.data import build_collection

CLI = ROOT / REGISTRY.parent
VARIANTS = [
    ('pd-neut-cwl_lbco-hrpt', LE_BAIL_APP, 'hrpt'),
    ('pd-xray-cwl_pbso4-lab', PAWLEY_APP, 'lab'),
]
REGRESSION_PINS = json.loads(PINS.read_text(encoding='utf-8'))['projects']
DATA_LOOP = re.compile(r'^loop_\s*\n(?:_data\.\S+[^\S\n]*\n)+((?:[^_#\n][^\n]*\n)+)', re.MULTILINE)


def rows():
    return yaml.safe_load((ROOT / REGISTRY).read_text(encoding='utf-8'))['projects']


def measured_points(case, bank):
    source = CLI / case / 'project/experiments' / f'{bank}.edi'
    match = DATA_LOOP.search(source.read_text(encoding='utf-8'))
    assert match, f'The committed experiment for {case} contains its measured points'
    return tuple(tuple(line.split()) for line in match[1].splitlines())


@pytest.mark.parametrize(('parent', 'variant', 'bank'), VARIANTS)
def test_same_measurement_declares_its_parent(parent, variant, bank):
    assert measured_points(parent, bank) == measured_points(variant, bank), (
        f'{parent} and {variant} use the same measured points'
    )
    registry = {row['id']: row for row in rows()}
    assert registry[variant].get('variant-of') == parent, (
        f'The catalogue must declare {variant} as a variant of {parent}'
    )


@pytest.mark.parametrize(
    ('case', 'terms'),
    [
        (CERIA_ROUND_ROBIN, ('standard', 'instrument', 'broadening|profile|resolution')),
        (CERIA_ROUND_ROBIN_SAMPLE, ('size|broadening', 'sample|nano')),
    ],
)
def test_round_robin_titles_describe_the_measurement(case, terms):
    assert measured_points(CERIA_ROUND_ROBIN, 'standard') != measured_points(
        CERIA_ROUND_ROBIN_SAMPLE, 'sample'
    ), 'The annealed standard and the broadened sample contain different measured points'
    row = next(row for row in rows() if row['id'] == case)
    title = row['title'].casefold()
    assert all(re.search(term, title) for term in terms), (
        f'The title of {case} names the specimen and the purpose of its measurement'
    )


def test_catalogue_checker_rejects_an_undeclared_copy(tmp_path):
    original = CERIA_ROUND_ROBIN
    duplicate = 'pd-xray-cwl_calibration-copy'
    cli = tmp_path / REGISTRY.parent
    cli.mkdir(parents=True)
    for folder in ('docs/user/tutorials', 'app/examples'):
        path = tmp_path / folder
        path.parent.mkdir(parents=True, exist_ok=True)
        path.symlink_to(ROOT / folder, target_is_directory=True)
    for case in CLI.iterdir():
        if case.is_dir():
            (cli / case.name).symlink_to(case, target_is_directory=True)

    copy = cli / duplicate
    shutil.copytree(CLI / original, copy)
    project = copy / 'project/project.edi'
    raw = project.read_text(encoding='utf-8')
    raw = re.sub(r'^_metadata\.name\s+.*$', f'_metadata.name {duplicate}', raw, flags=re.MULTILINE)
    raw = re.sub(
        r'^_metadata\.title\s+.*$',
        '_metadata.title "Ceria calibration copy · Laboratory X-ray"',
        raw,
        flags=re.MULTILINE,
    )
    project.write_text(raw, encoding='utf-8')
    source = (ROOT / REGISTRY).read_text(encoding='utf-8')
    extra = (
        f'  - id: {duplicate}\n'
        '    title: Ceria calibration copy\n'
        '    short-name: Ceria calibration copy\n'
        '    user-facing: true\n'
        '    interfaces: [cli]\n'
        '    executing: false\n'
    )
    registry = tmp_path / REGISTRY

    def reported(relation=''):
        registry.write_text(source + extra + relation, encoding='utf-8')
        return [
            problem
            for problem in check(tmp_path)
            if original in problem
            and duplicate in problem
            and re.search(r'duplicate|same|measurement', problem, re.IGNORECASE)
        ]

    assert reported(), (
        'The registry checker must identify both IDs when an undeclared catalogue copy has the '
        'same sample, instrument and measured data under a different title'
    )
    assert not reported(f'    variant-of: {original}\n'), (
        'Declaring the matching parent resolves the duplicate-measurement error'
    )


@pytest.mark.parametrize('case', REGRESSION_PINS)
def test_saved_fit_regression_pins_remain_unchanged(case):
    pin = REGRESSION_PINS[case]
    folder = CLI / case
    assert project_digest(folder) == pin['project'], (
        f'{case} must retain the saved model and data that determine its fit'
    )
    assert result_digest(folder / 'expected.json') == pin['expected'], (
        f'{case} must retain its committed result values, bounds and fit conditions'
    )


def test_catalogue_fits_remain_in_their_existing_ci_cadence():
    registry = {row['id']: row for row in rows()}
    for case, pin in REGRESSION_PINS.items():
        assert registry[case]['executing'] == pin['executing'], (
            f'{case} must retain its registered fit execution'
        )
        assert registry[case].get('offline', False) == pin['offline'], (
            f'{case} must retain its registered offline policy'
        )


@pytest.mark.parametrize(
    ('parent', 'variant'), [(parent, variant) for parent, variant, _ in VARIANTS]
)
def test_docs_lists_variant_with_its_parent(parent, variant):
    catalogue = (CLI / 'index.md').read_text(encoding='utf-8')
    method = variant.removeprefix(parent + '_').replace('-', ' ')
    assert any(
        f'{parent}/' in line and (variant in line or method in line.casefold())
        for line in catalogue.splitlines()
    ), f'The docs catalogue shows {method} with {parent}'


@pytest.fixture(scope='module')
def published_collection(tmp_path_factory):
    destination = tmp_path_factory.mktemp('variant-collection')
    assert build_collection.populate(destination) == 0, (
        'The collection publisher can package the example projects'
    )
    assert build_collection.index(destination) == 0, (
        'The collection publisher produces the downloadable example index'
    )
    return destination


@pytest.mark.parametrize('variant', [variant for _, variant, _ in VARIANTS])
def test_python_and_cli_open_the_published_variant_by_id(published_collection, tmp_path, variant):
    python_folder = Path(
        edi.download_data(variant, tmp_path / 'python', source=published_collection)
    )
    answer = subprocess.run(
        [
            sys.executable,
            '-m',
            'edi',
            'download-data',
            variant,
            '--source',
            str(published_collection),
            '--destination',
            str(tmp_path / 'cli'),
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert answer.returncode == 0, f'The CLI can download {variant} by ID: {answer.stderr}'
    original = CLI / variant / 'project/project.edi'
    _, marker, downloaded = answer.stdout.strip().rpartition(' is at ')
    assert marker and downloaded, f'The CLI reports the downloaded location of {variant}'
    cli_folder = Path(downloaded)
    assert cli_folder.is_relative_to(tmp_path / 'cli'), (
        f'The CLI unpacks {variant} under the requested destination'
    )
    cli_project = cli_folder / 'project.edi'
    assert (python_folder / 'project.edi').read_bytes() == original.read_bytes(), (
        f'The Python ID resolves to the committed {variant} rather than its parent'
    )
    assert cli_project.read_bytes() == original.read_bytes(), (
        f'The CLI ID resolves to the committed {variant} rather than its parent'
    )


@pytest.mark.parametrize(
    ('parent', 'variant'), [(parent, variant) for parent, variant, _ in VARIANTS]
)
def test_cli_project_list_identifies_the_parent(published_collection, parent, variant):
    answer = subprocess.run(
        [
            sys.executable,
            '-m',
            'edi',
            'list-data',
            '--source',
            str(published_collection),
            '--kind',
            'project',
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert answer.returncode == 0, 'The CLI can list the published example projects'
    lines = answer.stdout.splitlines()
    parent_id = re.compile(rf'(?<![\w-]){re.escape(parent)}(?![\w-])')
    variant_id = re.compile(rf'(?<![\w-]){re.escape(variant)}(?![\w-])')
    matches = [index for index, line in enumerate(lines) if variant_id.search(line)]
    assert len(matches) == 1, f'The CLI list identifies {variant} exactly once'
    index = matches[0]
    line = lines[index]
    previous = lines[index - 1] if index else ''
    grouped = parent_id.search(previous) and len(line) - len(line.lstrip()) > len(previous) - len(
        previous.lstrip()
    )
    assert parent_id.search(line) or grouped, (
        f'The CLI list identifies {variant} as a variant of {parent}'
    )
