"""Measured-data options through the production Qt load paths."""

import json
import shutil
from pathlib import Path

import pytest

from tests.integration.app.online_load_host import run_online_host

ROOT = Path(__file__).resolve().parents[3]
D20_PROJECT = ROOT / 'docs/user/cli/pd-neut-cwl_cosio-d20_2k/project'


@pytest.fixture(scope='module')
def options_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('measured-data-options')
    project = mailbox / 'project'
    shutil.copytree(D20_PROJECT, project, ignore=shutil.ignore_patterns('analysis'))
    experiment = project / 'experiments/d20.edi'
    text = experiment.read_text(encoding='utf-8')
    data = text.split('_data.intensity_meas_su\n', 1)[1]
    measured = mailbox / 'd20.xye'
    measured.write_text(data, encoding='utf-8')
    second = mailbox / 'second.xye'
    second.write_text('18 51 3\n19 61 4\n20 89 6\n', encoding='utf-8')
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
            'directory': mailbox.as_uri(),
            'measured': measured.as_uri(),
            'second': second.as_uri(),
        }),
        encoding='utf-8',
    )
    with run_online_host(
        mailbox, session_type='MeasuredDataOptionsSession', failure_entries=False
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
