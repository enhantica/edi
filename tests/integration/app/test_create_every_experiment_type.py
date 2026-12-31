"""Create an experiment of every type in a project that holds a structure."""

import json

import pytest

from tests.integration.app.online_load_host import run_online_host
from tests.integration.app.test_load_file_families import prepare_inputs

# h k l, intensity, s.u. and, at time of flight, the wavelength each reflection was measured at.
CRYSTAL = [(1, 0, 0, 37.0, 2.0), (1, 1, 0, 48.0, 3.0), (1, 1, 1, 53.0, 4.0)]
WAVELENGTHS = (1.25, 1.75, 2.25)
KINDS = ('powder-cwl', 'powder-tof', 'crystal-cwl', 'crystal-tof')


def type_inputs(mailbox):
    """Write the reflection files and name where the cases save their projects."""
    inputs = prepare_inputs(mailbox)
    for name, rows in (
        ('crystal-cwl.dat', CRYSTAL),
        (
            'crystal-tof.dat',
            [(*row, wave) for row, wave in zip(CRYSTAL, WAVELENGTHS, strict=True)],
        ),
    ):
        file = mailbox / 'inputs' / name
        file.write_text(''.join(' '.join(map(str, row)) + '\n' for row in rows), encoding='utf-8')
        inputs['paths'][name] = file.as_uri()
    for kind in KINDS:
        for state in ('saved', 'empty'):
            inputs['paths'][f'{state}-{kind}'] = (mailbox / f'{state}-{kind}').as_uri()
    (mailbox / 'load-files.json').write_text(json.dumps(inputs), encoding='utf-8')


@pytest.fixture(scope='module')
def create_type_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('create-every-type')
    type_inputs(mailbox)
    with run_online_host(
        mailbox,
        session_type='CreateEveryTypeSession',
        failure_entries=False,
        request_timeout=90,
        hover_enabled=True,
        load_groups_only=True,
    ) as host:
        host.check('ground')
        yield host


@pytest.mark.parametrize('route', ['button', 'file', 'joint'])
@pytest.mark.parametrize('kind', KINDS)
def test_a_created_experiment_stays_with_and_without_data(create_type_host, kind, route):
    create_type_host.check('create_type', f'{kind}-{route}')


@pytest.mark.parametrize('kind', ['crystal-cwl', 'crystal-tof'])
def test_a_single_crystal_created_with_its_file_can_be_undone(create_type_host, kind):
    create_type_host.check('create_undo', kind)
