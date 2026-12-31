"""Exercise release-facing application paths through the production Qt runner."""

import json
import os
import shutil
import subprocess
import time
from pathlib import Path

import pytest

from tests.fixtures.online_links.project import (
    FIXTURE,
    SCAN,
    digest,
    link_experiment,
    scan_project,
)
from tests.fixtures.ui_responsiveness.tab_inventory import declared_tabs

ROOT = Path(__file__).resolve().parents[3]
TAB_FIXTURES = (
    {'tag': 'powder-cw', 'name': 'pd-neut-cwl_lbco-hrpt', 'measured': True, 'powder': True},
    {'tag': 'powder-xray', 'name': 'pd-xray-cwl_pbso4-lab', 'measured': True, 'powder': True},
    {'tag': 'powder-tof', 'name': 'pd-neut-tof_ncaf-wish', 'measured': True, 'powder': True},
    {
        'tag': 'powder-simulated',
        'name': 'pd-neut-cwl_lbco_simulation',
        'measured': False,
        'powder': True,
    },
    {'tag': 'crystal-cw', 'name': 'sc-neut-cwl_tb2ti2o7-heidi', 'measured': True, 'powder': False},
    {'tag': 'crystal-tof', 'name': 'sc-neut-tof_taurine-senju', 'measured': True, 'powder': False},
    {
        'tag': 'crystal-simulated',
        'name': 'sc-neut-cwl_tb2ti2o7-heidi_simulation',
        'measured': False,
        'powder': False,
    },
)
LOAD_DIALOG_CASES = (
    'test_pattern_choice_layout',
    'test_dataset_choice_layout',
    'test_refused_series_keeps_the_reason',
    'test_one_pattern_asks_about_copy_in_measured_data',
    'test_first_pattern_copied_into_project',
    'test_first_pattern_linked_to_external_file',
)
INVITATION_TABS = {
    'project': {'tools'},
    'analysis': {'info', 'tools'},
    'report': {'extras', 'info', 'tools', 'settings'},
}
# ADR-0017's workflow views and ADR-0118's six sidebar tabs are independent of QML discovery.
REQUIRED_MAIN = {
    'home': set(),
    'project': {'description'},
    'structure': {'structure', 'pattern'},
    'experiment': {'pattern', 'meascalc', 'stacked', 'map'},
    'analysis': {
        'structure',
        'pattern',
        'meascalc',
        'correlations',
        'stacked',
        'map',
        'evolution',
    },
    'report': {'report'},
}
REQUIRED_SIDEBAR = {'basic', 'extras', 'info', 'text', 'tools', 'settings'}
TAB_CASE_LIMIT = 120
TAB_CENSUS_LIMIT = 300

CASES = (
    (
        (
            'series_names_and_examples',
            'SeriesNamesAndExamples',
            'test_dotted_files_make_a_saveable_joint_series',
        ),
        ('series_names_and_examples', 'SeriesNamesAndExamples', 'examples'),
        ('experiment_display', 'ExperimentDisplay', 'test_calculation_range_is_powder_only'),
        ('experiment_display', 'ExperimentDisplay', 'test_tabs_have_content'),
        (
            'experiment_display',
            'ExperimentDisplay',
            'test_open_tools_returns_to_main_when_it_loses_content',
        ),
        (
            'experiment_display',
            'ExperimentDisplay',
            'test_wish_axis_padding_follows_the_drawn_data',
        ),
        ('experiment_display', 'ExperimentDisplay', 'test_single_crystal_bars_start_at_zero'),
        (
            'parameter_field_precision',
            'ParameterFieldPrecision',
            'test_display_and_full_precision',
        ),
        (
            'parameter_field_precision',
            'ParameterFieldPrecision',
            'test_idle_notation_follows_value',
        ),
        (
            'parameter_field_precision',
            'ParameterFieldPrecision',
            'test_generated_parameter_cells_follow_value',
        ),
        (
            'visible_group_counts',
            'VisibleGroupCounts',
            'test_titles_follow_rows_hidden_by_the_structure_link',
        ),
    )
    + tuple(('load_dialog_choices', 'LoadDialogChoices', case) for case in LOAD_DIALOG_CASES)
    + (
        ('linked_nexus_axis', 'LinkedNexusAxis', 'test_missing_file_calibration_refuses_link'),
        ('linked_nexus_axis', 'LinkedNexusAxis', 'test_reopen_preserves_first_loaded_axis'),
        ('nexus_series_axis', 'NexusSeriesAxis', 'test_missing_calibration_refuses_series'),
        ('nexus_series_axis', 'NexusSeriesAxis', 'test_supported_series_keeps_axis'),
        ('nexus_series_axis', 'NexusSeriesAxis', 'test_legacy_series_opens_without_observations'),
    )
)


def write_inventory(directory):
    tabs = declared_tabs()
    assert REQUIRED_MAIN.keys() <= tabs.keys(), 'The app declares all required workflow pages'
    for page, areas in tabs.items():
        required = {
            'main': REQUIRED_MAIN.get(page, set()),
            'sidebar': REQUIRED_SIDEBAR if REQUIRED_MAIN.get(page) else set(),
        }
        for area, entries in areas.items():
            missing = required[area] - {tab['key'] for tab in entries}
            assert not missing, (
                f'{page} {area} declares every required tab, missing {sorted(missing)}'
            )
            areas[area] = [
                dict(
                    tab,
                    required=tab['key'] in required[area],
                    invites_ideas=area == 'sidebar'
                    and tab['key'] in INVITATION_TABS.get(page, ()),
                )
                for tab in entries
            ]
    (directory / 'workflow-tabs.json').write_text(
        json.dumps({'pages': tabs, 'fixtures': TAB_FIXTURES}), encoding='utf-8'
    )


def write_legacy_series(directory):
    projects = {}
    for axis in ('q', 'd'):
        project = directory / f'legacy-{axis}'
        scan_project(project, template='0')
        source = FIXTURE / f'series_uncalibrated_{axis}.h5'
        relative = f'../{source.name}' if axis == 'q' else f'{SCAN}/{source.name}'
        target = project / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        link_experiment(
            project, path=relative, member='/entry/data/I', digest=digest(source.read_bytes())
        )
        projects[axis] = project.as_uri()
    (directory / 'legacy-series.json').write_text(json.dumps(projects), encoding='utf-8')


@pytest.mark.parametrize(('file', 'suite', 'case'), CASES, ids=[case for _, _, case in CASES])
def test_release_application_behavior(tmp_path, file, suite, case):
    if case == 'examples':
        default = '0' if os.environ.get('CI') else '1'
        checkout_build = os.environ.get('EDI_TEST_TREE_COLLECTION', default) == '1'
        case = 'test_local_examples' if checkout_build else 'test_released_examples'
        if checkout_build:
            collection = (ROOT / 'build/collection').as_uri()
            (tmp_path / 'collection.json').write_text(json.dumps(collection), encoding='utf-8')
    if case == 'test_tabs_have_content':
        run_tab_census(tmp_path, file, suite, case)
        return
    if case == 'test_legacy_series_opens_without_observations':
        write_legacy_series(tmp_path)
    run_release_case(tmp_path, file, suite, qt_selector(case))


def release_case_invocation(tmp_path, file, suite, case):
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert runner.is_file(), 'The current production Qt acceptance runner must be available'
    environment = {
        **os.environ,
        'EDI_ACCEPTANCE_REFERENCE': str(tmp_path),
        'QT_QPA_PLATFORM': 'offscreen',
        'QT_QUICK_BACKEND': 'software',
        'XDG_CACHE_HOME': str(tmp_path / 'cache'),
        'XDG_CONFIG_HOME': str(tmp_path / 'config'),
    }
    environment.pop('EDI_ONLINE_SOURCES', None)
    command = [
        str(runner),
        '-input',
        str(Path(__file__).with_name(f'tst_{file}.qml')),
        '-o',
        '-,txt',
        f'{suite}::{case}',
    ]
    return command, environment


def run_release_case(tmp_path, file, suite, case, *, limit=120):
    command, environment = release_case_invocation(tmp_path, file, suite, case)
    result = subprocess.run(
        command,
        env=environment,
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
        timeout=limit,
    )
    output = result.stdout + result.stderr
    assert result.returncode == 0, (
        f'The requested production application check must pass:\n{output}'
    )
    function, _, tag = case.partition(':')
    witness = f'{suite}::{function}({tag})' if tag else f'{suite}::{function}('
    assert any(line.startswith('PASS') and witness in line for line in output.splitlines()), (
        f'The Qt runner must execute the requested application case:\n{output}'
    )
    assert '0 skipped' in output, f'The requested application case must not be skipped:\n{output}'


def qt_selector(case):
    # Qt reserves names ending in _data for data providers. Keep the pytest node IDs stable.
    if case == 'test_wish_axis_padding_follows_the_drawn_data':
        return 'test_wish_axis_padding_matches_drawn_samples'
    if case == 'test_one_pattern_asks_about_copy_in_measured_data':
        return 'test_one_pattern_asks_about_copy_in_measured_dialog'
    return case


def run_tab_census(tmp_path, file, suite, case):
    deadline = time.monotonic() + TAB_CENSUS_LIMIT
    for fixture in TAB_FIXTURES:
        tag = fixture['tag']
        directory = tmp_path / tag
        directory.mkdir()
        write_inventory(directory)
        remaining = deadline - time.monotonic()
        assert remaining > 0, f'The tab census must reach {tag} within {TAB_CENSUS_LIMIT} seconds'
        run_release_case(
            directory, file, suite, f'{case}:{tag}', limit=min(TAB_CASE_LIMIT, remaining)
        )
