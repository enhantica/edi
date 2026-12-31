"""Measured-data options through the production Qt load paths."""

import json
import re
import shutil
from math import asin, degrees, exp, sqrt
from pathlib import Path

import pytest

from tests.fixtures import wish_banks
from tests.fixtures.project_exports import powder
from tests.fixtures.unmeasured_powder import BEAM_MODES, observations, plain_bragg_rows, write_xye
from tests.integration.app.online_load_host import run_online_host

ROOT = Path(__file__).resolve().parents[3]
D20_PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_2k/project'
WISH_BANK = wish_banks.bank_paths(ROOT / wish_banks.PROJECT)[0]


def write_wish_pattern(mailbox):
    rows = wish_banks.read_source(WISH_BANK).decode().split('_data.intensity_meas_su\n', 1)[1]
    measured = mailbox / 'wish.xye'
    with measured.open('w', encoding='utf-8') as stream:
        for line in rows.splitlines():
            if line.strip():
                tof, _, intensity, uncertainty = line.split()
                stream.write(f'{tof} {intensity} {uncertainty}\n')
    return measured


def wavelength_refusal_inputs(mailbox):
    source = ROOT / 'tests/fixtures/projects/sc-neut-cwl_tb2ti2o7-heidi_basic/project'
    project = mailbox / 'missing-wavelength'
    shutil.copytree(source, project, ignore=shutil.ignore_patterns('analysis'))
    experiment = next((project / 'experiments').glob('*.edi'))
    lines = experiment.read_text(encoding='utf-8').split('loop_\n_refln.id', 1)[0].splitlines()
    experiment.write_text(
        '\n'.join(
            '_instrument.setup_wavelength ?'
            if line.startswith('_instrument.setup_wavelength ')
            else line
            for line in lines
        )
        + '\n',
        encoding='utf-8',
    )
    reflection = mailbox / 'wavelength-refusal.hkl'
    reflection.write_text('9 7 7 41 2\n', encoding='utf-8')
    return {'project': project.as_uri(), 'reflection': reflection.as_uri()}


def prepared_shared_xray(mailbox):
    source = ROOT / 'tests/fixtures/projects/pd-xray-cwl_pbso4-lab/project'
    project = mailbox / 'shared-xray'
    shutil.copytree(source, project)
    lab = project / 'experiments/lab.edi'
    header, observations = lab.read_text(encoding='utf-8').split('_data.intensity_meas_su\n', 1)
    short_pattern = (
        header + '_data.intensity_meas_su\n' + '\n'.join(observations.splitlines()[:80]) + '\n'
    )
    lab.write_text(short_pattern, encoding='utf-8')
    (project / 'experiments/second.edi').write_text(
        short_pattern.replace('data_lab', 'data_second', 1).replace(
            '_instrument.setup_wavelength_2_to_1_ratio 0.5',
            '_instrument.setup_wavelength_2_to_1_ratio 0',
            1,
        ),
        encoding='utf-8',
    )
    analysis = project / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text(encoding='utf-8').replace(
            '_fitting_mode.type single', '_fitting_mode.type joint'
        )
        + '\nloop_\n_parametric_fit_shared.parameter_unique_name\n'
        + 'second.instrument.setup_wavelength_2\n',
        encoding='utf-8',
    )
    return project.as_uri()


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
    prepared = {}
    for kind, setup in {
        'fresh': grid,
        'regions': regions + grid,
        'background': background + grid,
        'auto-background': background + '_background_estimate.mode auto\n\n' + grid,
        'scale': link_loop + grid,
        'all': link_loop + regions + background + grid,
        'all-uncalibrated': link_loop + regions + background + grid,
        'series-uncalibrated': link_loop + grid,
        'order': link_loop + background + '_background_estimate.use_model subtract\n\n' + grid,
    }.items():
        target = project.parent / kind
        shutil.copytree(project, target)
        header = before
        if kind.endswith('-uncalibrated'):
            header = re.sub(
                r'(?m)^_instrument\.setup_wavelength [^\n]+',
                '_instrument.setup_wavelength ?',
                before,
            )
        (target / 'experiments/d20.edi').write_text(header + setup, encoding='utf-8')
        prepared[kind] = target.as_uri()
    return prepared


def region_patterns(mailbox, d20):
    wish = write_wish_pattern(mailbox)
    unmeasured = {}
    for tag, beam_mode in zip(('cwl', 'tof'), BEAM_MODES, strict=True):
        for padded in (True, False):
            case = tag + ('-padded' if padded else '-measured')
            rows, intervals = observations(beam_mode, padded)
            path = mailbox / f'{case}.xye'
            write_xye(path, rows)
            unmeasured[case] = {
                'beamMode': beam_mode,
                'path': path.as_uri(),
                'observations': plain_bragg_rows(rows),
                'skippedNonpositive': int(padded),
                'intervals': intervals,
            }
        rows, _ = observations(beam_mode, False)
        x, y, _ = rows[40]
        rows[40] = (x, y, 0)
        path = mailbox / f'{tag}-singleton.xye'
        write_xye(path, rows)
        unmeasured[f'{tag}-singleton'] = {
            'beamMode': beam_mode,
            'path': path.as_uri(),
            'observations': rows,
            'intervals': [(x, x)],
            'skippedNonpositive': 0,
        }
        # Runs of empty bins by row index: five places, six, and every second of the first 81 bins.
        five = [(10, 10), (20, 21), (30, 30), (45, 45), (60, 62)]
        for name, runs in (
            ('five', five),
            ('six', [*five, (80, 80)]),
            ('many', [(i, i) for i in range(0, 81, 2)]),
        ):
            rows, _ = observations(beam_mode, False)
            for first, last in runs:
                for index in range(first, last + 1):
                    rows[index] = (rows[index][0], 0, 0)
            path = mailbox / f'{tag}-{name}.xye'
            write_xye(path, rows)
            unmeasured[f'{tag}-{name}'] = {
                'beamMode': beam_mode,
                'path': path.as_uri(),
                'observations': rows,
                'intervals': [(rows[first][0], rows[last][0]) for first, last in runs],
                'count': None
                if name == 'five'
                else {
                    'points': sum(last - first + 1 for first, last in runs),
                    'places': len(runs),
                },
                'skippedNonpositive': 0,
            }
    for tag, beam_mode, source, interior in (
        ('cwl', BEAM_MODES[0], d20, 40),
        ('tof', BEAM_MODES[1], wish.read_text(encoding='utf-8'), 100000),
    ):
        rows = [tuple(map(float, row.split())) for row in source.splitlines() if row.strip()]
        index = min(range(len(rows)), key=lambda index: abs(rows[index][0] - interior))
        coordinate, counts, _ = rows[index]
        rows[index] = (coordinate, counts, 0)
        path = mailbox / f'{tag}-mixed.xye'
        write_xye(path, rows)
        unmeasured[f'{tag}-mixed'] = {
            'beamMode': beam_mode,
            'path': path.as_uri(),
            'intervals': [(coordinate, coordinate)],
            'legacyReason': 'direct beam' if tag == 'cwl' else 'noisy end',
        }
    for name, case in unmeasured.items():
        rows = [tuple(map(float, row.split())) for row in (mailbox / f'{name}.xye').open()]
        case['countedWithoutUncertainty'] = sum(y > 0 and su == 0 for _, y, su in rows)
    return {'wish': wish.as_uri(), 'unmeasured': unmeasured}


def prepared_unchecked_region_option(mailbox):
    cases = {}
    for mode in ('neutron', 'tof'):
        setup = powder.experiment_text(
            mode,
            links='salt 0.4',
            overrides={
                '_background.type': 'line-segment',
                '_background.x_min': None,
                '_background.x_max': None,
            },
        ).split('loop_\n_background.', 1)[0]
        source = powder.write_project(mailbox / f'{mode}-unchecked', mode, experiment=setup)
        spacing = powder.CELL / sqrt(8)
        center, width = (
            (powder.DIFC * spacing - 1.54 * spacing**2, 45)
            if mode == 'tof'
            else (degrees(2 * asin(2.4 / (2 * spacing))), 0.2)
        )
        rows = [
            (x, y + 5000 * exp(-(((x - center) / width) ** 2)), su)
            for x, y, su in powder.observations(mode)
        ]
        index = len(rows) // 2
        admitted = rows[:index] + rows[index + 1 :]
        missing = [*rows[:index], (rows[index][0], 1, 0), *rows[index + 1 :]]
        clean = mailbox / f'{mode}-omitted.xye'
        padded = mailbox / f'{mode}-unknown.xye'
        write_xye(clean, admitted)
        write_xye(padded, missing)
        weight = sum(1 / su**2 for _, _, su in admitted)
        mean = sum(y / su**2 for _, y, su in admitted) / weight
        cases[mode] = {
            'project': source.as_uri(),
            'clean': clean.as_uri(),
            'padded': padded.as_uri(),
            'mean': mean,
        }
    return cases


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
            **region_patterns(mailbox, data),
            'unchecked': prepared_unchecked_region_option(mailbox),
            'refusal': wavelength_refusal_inputs(mailbox),
            'shared_xray': prepared_shared_xray(mailbox),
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
        # The three order comparisons reuse the same measured default transaction.
        host.check('record_automatic_order')
        yield host


@pytest.mark.parametrize('route', ['file', 'web', 'batch', 'prepared'])
def test_cancel_after_read_leaves_project_and_undo_unchanged(options_host, route):
    options_host.check('cancel_options', route)


@pytest.mark.parametrize('option', ['defaults', 'scale', 'background', 'excluded regions'])
def test_d20_options_apply_with_data_in_one_undo(options_host, option):
    options_host.check('apply_options', option)


@pytest.mark.parametrize('source', ['missing', 'experiment', 'file'])
def test_wavelength_is_only_requested_when_missing(options_host, source):
    options_host.check('wavelength', source)


@pytest.mark.parametrize('route', ['file', 'web', 'batch', 'prepared'])
def test_settings_skip_uses_defaults_when_values_are_available(options_host, route):
    options_host.check('skip_options', route)


@pytest.mark.parametrize(
    'kind', ['powder-cwl', 'powder-xray', 'powder-tof', 'crystal-cwl', 'crystal-tof']
)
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


@pytest.mark.parametrize('control', ['regions-first', 'unmasked', 'scale-first'])
def test_load_applies_regions_then_background_then_scale(options_host, control):
    options_host.check('automatic_order', control)


def test_refused_options_preserve_measured_data_and_undo(options_host):
    options_host.check('refused_options')


def test_declined_auto_background_stays_installed_on_the_new_pattern(options_host):
    options_host.check('preserved_auto_background')


def test_checked_scale_keeps_the_declined_empty_manual_background(options_host):
    options_host.check('empty_manual_background')


@pytest.mark.parametrize(
    'outcome', ['copy-cancel', 'linked-cancel', 'copy-error', 'copy-retired', 'copy-refused']
)
def test_unloaded_series_releases_copies_at_settlement(options_host, outcome):
    options_host.check('copied_series', outcome)


def test_batch_wavelength_answer_applies_only_to_the_file_missing_it(options_host):
    options_host.check('mixed_wavelength')


def test_region_suggestions_have_no_inputs_and_can_be_declined(options_host):
    options_host.check('region_suggestion_unchecked')


def test_sidebar_estimate_adds_detected_regions_in_one_undo(options_host):
    options_host.check('sidebar_estimate')


def test_wish_load_offers_measured_tof_ends(options_host):
    options_host.check('tof_region_note')


def test_popup_wavelength_refusal_names_the_unreachable_reflection(options_host):
    options_host.check('wavelength_refusal')


def test_popup_refuses_xray_ratio_without_second_wavelength(options_host):
    options_host.check('xray_doublet_pair')


def test_sidebar_tof_estimate_undo_removes_both_ends(options_host):
    options_host.check('tof_estimate_undo')


@pytest.mark.parametrize('order', ['ratio-first', 'wavelength-first'])
def test_xray_load_revalidates_both_fields_and_checks_main_tab_writes(options_host, order):
    options_host.check('xray_complete_draft', order)


@pytest.mark.parametrize('operation', ['added', 'replaced'])
def test_tof_load_reports_why_each_excluded_region_was_added(options_host, operation):
    options_host.check('tof_load_message', operation)


def test_main_tab_refuses_shared_wavelength_when_another_bank_needs_it(options_host):
    options_host.check('shared_xray_wavelength')


@pytest.mark.parametrize('route', ['missing-target', 'nonlocal-scan'])
def test_copied_series_publication_keeps_files_during_an_unrelated_refusal(options_host, route):
    options_host.check('copied_series_publication', route)


@pytest.mark.parametrize(
    'case', ['cwl-padded', 'tof-padded', 'cwl-measured', 'tof-measured', 'cwl-mixed', 'tof-mixed']
)
def test_load_dialog_reports_unmeasured_regions(options_host, case):
    options_host.check('unmeasured_regions', case)


@pytest.mark.parametrize('mode', ['cwl', 'tof'])
def test_load_dialog_confirms_an_isolated_unmeasured_point(options_host, mode):
    options_host.check('unmeasured_regions', f'{mode}-singleton')


@pytest.mark.parametrize('mode', ['cwl', 'tof'])
@pytest.mark.parametrize('places', ['five', 'six', 'many'])
def test_load_names_five_unmeasured_places_and_counts_more_in_one_line(options_host, mode, places):
    options_host.check('unmeasured_regions', f'{mode}-{places}')


def test_load_message_separates_unmeasured_interval_from_a_region_replacement(options_host):
    options_host.check('unmeasured_replacement_message')


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
def test_disabled_region_step_keeps_unmeasured_points_out_of_estimates_and_fit(options_host, mode):
    options_host.check('unmeasured_with_regions_off', mode)
