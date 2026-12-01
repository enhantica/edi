"""Measured-data options through the production Qt load paths."""

import json
import shutil
from pathlib import Path

import pytest

from tests.integration.app.online_load_host import run_online_host

ROOT = Path(__file__).resolve().parents[3]
D20_PROJECT = ROOT / 'docs/user/cli/pd-neut-cwl_cosio-d20_2k/project'


def prepared_setups(project, before, links, grid):
    regions = (
        'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
        '1 12.25 13.75\n2 25.25 26.75\n\n'
    )
    background = (
        '_background.type line-segment\n\n'
        'loop_\n_background.id\n_background.position\n_background.intensity\n'
        '1 8 93\n2 147 227\n\n'
    )
    link_loop = 'loop_\n_linked_structure.structure_id\n' + links
    earlier = 'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n' + ''.join(
        f'{x} {40 + x // 4 + max(0, 100 - 10 * abs(x - 42))} 3\n' for x in range(8, 149)
    )
    prepared = {}
    for kind, setup in {
        'fresh': grid,
        'regions': regions + earlier,
        'background': background + earlier,
        'auto-background': background + '_background_estimate.mode auto\n\n' + earlier,
        'scale': link_loop + earlier,
        'all': link_loop + regions + background + earlier,
        'order': link_loop + background + '_background_estimate.use_model subtract\n\n' + earlier,
    }.items():
        target = project.parent / kind
        shutil.copytree(project, target)
        (target / 'experiments/d20.edi').write_text(before + setup, encoding='utf-8')
        prepared[kind] = target.as_uri()
    return prepared


@pytest.fixture(scope='module')
def options_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('measured-data-options')
    project = mailbox / 'project'
    shutil.copytree(D20_PROJECT, project, ignore=shutil.ignore_patterns('analysis'))
    experiment = project / 'experiments/d20.edi'
    text = experiment.read_text(encoding='utf-8')
    data = text.split('_data.intensity_meas_su\n', 1)[1]
    data_folder = mailbox / 'incoming'
    data_folder.mkdir()
    measured = data_folder / 'd20.xye'
    measured.write_text(data, encoding='utf-8')
    second = mailbox / 'second.xye'
    second.write_text('18 51 3\n19 61 4\n20 89 6\n', encoding='utf-8')
    series = []
    for bank, source in [('beam', measured), ('sample', second)]:
        for number in (1, 2):
            member = mailbox / f'{bank}-{number}.xye'
            shutil.copyfile(source, member)
            series.append(member.as_uri())
    reflection = mailbox / 'uncalibrated.hkl'
    reflection.write_text('1 1 1 41 2\n2 2 0 73 4\n3 2 0 290 9\n', encoding='utf-8')
    before, remainder = text.split('loop_\n_excluded_region.id', 1)
    links = remainder.split('loop_\n_linked_structure.structure_id\n', 1)[1]
    links = links.split('_background.type', 1)[0].replace('1.817226()', '0.03125')
    grid = (
        '_data_range.two_theta_min 0.0953\n'
        '_data_range.two_theta_max 150.6953\n'
        '_data_range.two_theta_step 0.1\n'
    )
    experiment.write_text(
        before + 'loop_\n_linked_structure.structure_id\n' + links + grid, encoding='utf-8'
    )
    (mailbox / 'inputs.json').write_text(
        json.dumps({
            'project': project.as_uri(),
            'directory': data_folder.as_uri(),
            'measured': measured.as_uri(),
            'second': second.as_uri(),
            'series': series,
            'reflection': reflection.as_uri(),
            'prepared': prepared_setups(project, before, links, grid),
        }),
        encoding='utf-8',
    )
    with run_online_host(
        mailbox,
        session_type='MeasuredDataOptionsSession',
        load_groups_only=True,
        failure_entries=False,
        request_timeout=60,
    ) as host:
        yield host


@pytest.mark.parametrize('route', ['file', 'web', 'batch', 'replace'])
def test_cancel_after_read_leaves_project_and_undo_unchanged(options_host, route):
    options_host.check('cancel_options', route)


@pytest.mark.parametrize('option', ['defaults', 'scale', 'background', 'excluded regions'])
def test_d20_options_apply_with_data_in_one_undo(options_host, option):
    options_host.check('apply_options', option)


@pytest.mark.parametrize('source', ['missing', 'experiment', 'file'])
def test_wavelength_is_only_requested_when_missing(options_host, source):
    options_host.check('wavelength', source)


@pytest.mark.parametrize('route', ['file', 'web', 'batch', 'replace'])
def test_settings_skip_uses_defaults_when_values_are_available(options_host, route):
    options_host.check('skip_options', route)


@pytest.mark.parametrize('kind', ['powder-xray', 'powder-tof', 'crystal-cwl', 'crystal-tof'])
def test_registered_types_get_their_own_essential_fields(options_host, kind):
    options_host.check('essential_fields', kind)


def test_batch_acceptance_applies_once(options_host):
    options_host.check('apply_batch')


def test_fresh_load_defaults_to_all_three_automatic_steps(options_host):
    options_host.check('fresh_choices')


@pytest.mark.parametrize('kind', ['regions', 'background', 'scale'])
@pytest.mark.parametrize('selection', ['checked', 'unchecked'])
def test_reload_honors_each_automatic_checkbox_with_earlier_values(options_host, kind, selection):
    options_host.check('reload_choices', f'{kind}-{selection}')


def test_load_applies_regions_then_background_then_scale(options_host):
    options_host.check('automatic_order')


def test_refused_options_preserve_measured_data_and_undo(options_host):
    options_host.check('refused_options')


def test_declined_auto_background_stays_installed_on_the_new_pattern(options_host):
    options_host.check('preserved_auto_background')


def test_checked_scale_keeps_the_declined_empty_manual_background(options_host):
    options_host.check('empty_manual_background')


def test_copied_series_waits_for_options_and_removes_copies_on_cancel(options_host):
    options_host.check('copied_series')
    assert not (options_host.mailbox / 'project' / 'scans' / 'series').exists(), (
        'A cancelled copied series leaves no staged directory or member behind'
    )


def test_batch_wavelength_answer_applies_only_to_the_file_missing_it(options_host):
    options_host.check('mixed_wavelength')


def test_disabling_regions_bypasses_an_invalid_suggestion_without_applying_it(options_host):
    options_host.check('invalid_region_unchecked')
