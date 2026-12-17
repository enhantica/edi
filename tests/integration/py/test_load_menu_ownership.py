"""Hold the shared load menu's reach and exercise the shipped lint check."""

import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.load_file_families import INSTRUMENT, POWDER, REFLECTIONS
from tests.integration.py.test_scan_app_contract import block

ROOT = Path(__file__).resolve().parents[3]
CHECKER = Path('tools/checks/load_menus.py')
SUFFIX = re.compile(r'"(\.[a-z][a-z0-9]*)"')

CONTROL = """import QtQuick
import edi.app
Item {
    LoadFileMenu {
        kind: LoadFileMenu.MeasuredData
        sampleForm: "powder"
        namePrefix: "observations"
        onFamilyChosen: family => ApplicationInfo.chooseExperimentData(null, family)
    }
}
"""


def test_menu_family_inventory_covers_existing_reader_aliases():
    core = ROOT / 'core/src'
    nexus = block((core / 'nexus_read.cpp').read_text(), 'bool has_hdf5_extension(')
    instruments = block((core / 'instrument_file.cpp').read_text(), 'instrument_formats()')
    by_key = {key: hints.split() for key, _, hints in POWDER}
    assert set(SUFFIX.findall(nexus)) == set(by_key['nexus']), (
        'The NeXus family includes every suffix the HDF5 reader recognizes'
    )
    declared_instruments = {hint for _, _, hints in INSTRUMENT for hint in hints.split()}
    assert set(SUFFIX.findall(instruments)) == declared_instruments, (
        'The instrument families account for every readable instrument format suffix'
    )
    for families in (POWDER, REFLECTIONS, INSTRUMENT):
        suffixes = [suffix for _, _, hints in families for suffix in hints.split()]
        assert len(suffixes) == len(set(suffixes)), (
            'Each readable suffix belongs to exactly one family for its kind and sample form'
        )


def test_experiment_choosers_use_the_shared_menu_component():
    source = (ROOT / 'app/qml/Pages/Experiment/ExperimentsGroup.qml').read_text(encoding='utf-8')
    instances = re.findall(r'(?m)^\s*LoadFileMenu\s*\{\s*id:\s*(\w+)', source)
    assert set(instances) >= {'dataMenu', 'instrumentMenu'}, (
        'Both measured-data and instrument loads instantiate the approved shared menu'
    )


def run_checker(root):
    assert (root / CHECKER).is_file(), 'The app provides the shared menu ownership lint check'
    return subprocess.run(
        [sys.executable, str(root / CHECKER)],
        cwd=root,
        capture_output=True,
        text=True,
        timeout=8,
        check=False,
    )


def test_shipped_qml_passes_the_shared_menu_lint():
    result = run_checker(ROOT)
    assert result.returncode == 0, (
        'Measured and instrument chooser routes in the shipped app pass shared menu lint: '
        + result.stdout
        + result.stderr
    )


@pytest.fixture(scope='module')
def lint_tree(tmp_path_factory):
    root = tmp_path_factory.mktemp('load-menu-lint')
    shutil.copytree(ROOT / 'tools/checks', root / 'tools/checks')
    (root / 'core/src').mkdir(parents=True)
    for name in ('file_families.cpp', 'instrument_file.cpp'):
        source = ROOT / 'core/src' / name
        if source.is_file():
            shutil.copyfile(source, root / 'core/src' / name)
    qml = root / 'app/qml'
    qml.mkdir(parents=True)
    (qml / 'Approved.qml').write_text(CONTROL, encoding='utf-8')
    return root, qml


@pytest.mark.parametrize(
    'menu',
    [
        'Menu { LoadMenuItem { hint: ".gsa .fxye" } }',
        'Menu { Repeater { model: FileFamilies.measured("powder"); delegate: MenuItem {} } }',
        'Menu { MenuItem { onTriggered: ApplicationInfo.chooseExperimentData(null, null) } }',
    ],
    ids=['literal-suffixes', 'second-menu-using-core-table', 'chooser-outside-shared-menu'],
)
def test_lint_refuses_a_second_file_loading_menu(lint_tree, menu):
    root, qml = lint_tree
    control = run_checker(root)
    assert control.returncode == 0, (
        'A chooser handler inside the shared menu passes lint: ' + control.stdout + control.stderr
    )
    planted = qml / 'OtherMenu.qml'
    bypasses = [menu]
    if 'chooseExperimentData' in menu:
        bypasses.extend(
            f'Menu {{ MenuItem {{ onTriggered: WebFiles.openFiles("{suffix}", false) }} }}'
            for suffix in ('.h5', '.cif')
        )
    try:
        for bypass in bypasses:
            planted.write_text(
                'import QtQuick.Controls\nimport edi.app\n' + bypass, encoding='utf-8'
            )
            result = run_checker(root)
            assert result.returncode == 1 and planted.name in result.stdout + result.stderr, (
                'The shared menu lint rejects and identifies the independently planted QML menu: '
                + bypass
            )
    finally:
        planted.unlink()
