"""Exercise the first Create experiment picker on a structure-only project."""

import json
import shutil

import pytest

from tests.integration.app.online_load_host import ROOT, run_online_host


def write_structure(path, edge, sites):
    """Use independent P1 cells with different reflection and structure-factor work."""
    positions = ''.join(
        f'Si{i + 1} Si {((i * 13 + 1) % 101) / 101:.8f} '
        f'{((i * 23 + 5) % 103) / 103:.8f} {((i * 31 + 9) % 107) / 107:.8f}\n'
        for i in range(sites)
    )
    path.write_text(
        f'data_{path.stem}\n_cell_length_a {edge}\n_cell_length_b {edge}\n'
        f'_cell_length_c {edge}\n_cell_angle_alpha 90\n_cell_angle_beta 90\n'
        '_cell_angle_gamma 90\n_space_group_name_H-M_alt "P 1"\n'
        'loop_\n_atom_site_label\n_atom_site_type_symbol\n_atom_site_fract_x\n'
        '_atom_site_fract_y\n_atom_site_fract_z\n' + positions,
        encoding='ascii',
    )


@pytest.fixture(scope='module')
def first_experiment_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('first-experiment-chooser')
    write_structure(mailbox / 'small.cif', 4, 1)
    write_structure(mailbox / 'large.cif', 30, 24)
    (mailbox / 'empty-folder').mkdir()
    (mailbox / 'bad.xye').write_text('No measurement rows.\n', encoding='ascii')
    (mailbox / 'bad.prm').write_text('No instrument coefficients.\n', encoding='ascii')
    fixtures = ROOT / 'tests/fixtures/online_sources'
    collection = mailbox / 'collection'
    shutil.copytree(fixtures / 'easydiffraction', collection)
    index = collection / 'index.json'
    manifest = json.loads(index.read_text(encoding='utf-8'))
    failures = json.loads((fixtures / 'failure_entries.json').read_text(encoding='utf-8'))
    manifest['entries'].extend(entry for entry in failures if entry['id'] == 'corrupt-data')
    index.write_text(json.dumps(manifest), encoding='utf-8')
    shutil.copyfile(fixtures / 'corrupt.xye', collection / 'data/corrupt.xye')
    with run_online_host(
        mailbox,
        session_type='CreateFirstExperimentSession',
        collection_root=collection,
        failure_entries=False,
        request_timeout=90,
        managed_display=True,
    ) as host:
        yield host


@pytest.mark.parametrize('size', ['small', 'large'])
@pytest.mark.parametrize('source', ['files', 'folder', 'database', 'address', 'instrument'])
def test_first_experiment_source_requests_one_chooser_and_recovers(
    first_experiment_host, size, source
):
    first_experiment_host.check('first_experiment_chooser', f'{size}-{source}')


def test_a_database_entry_is_collected_until_create(first_experiment_host):
    first_experiment_host.check('database_entry')
