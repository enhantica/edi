"""Exercise all-or-nothing web loads and partial recovery of saved links on loopback."""

import importlib
import json
from pathlib import Path

import pytest

from tests.fixtures.gsas_measured.patterns import manual_pattern
from tests.fixtures.joint_series import cases
from tests.fixtures.online_links.http import serve_online_files
from tests.fixtures.online_links.project import FIXTURE, cubic_lbco, digest
from tests.integration.app.online_load_host import run_online_host

TEXT_PATTERNS = {
    '01-first.dat': b'20 25 5\n35 36 6\n50 49 7\n',
    '02-second.dat': b'25 9 3\n40 16 4\n55 25 5\n',
}
NEXUS_PATTERNS = {
    '03-observed.nxs': FIXTURE / 'centres.h5',
    '04-observed.h5': FIXTURE / 'centres.h5',
    '05-observed.hdf': FIXTURE / 'centres.h5',
    '06-observed.nx5': FIXTURE / 'centres.h5',
    '07-observed.hdf5': FIXTURE / 'centres.h5',
}
# The manual specifies centidegrees in constant-wavelength FXYE records.
GSAS = manual_pattern(
    'BANK 3 3 3 CONS 1250 250 0 0 FXYE', '1250 20 2', '1500 48 4', '1750 128 8'
).encode('ascii')
FOLDER_CASES = {
    'readable': NEXUS_PATTERNS,
    'with-gsas': {'03-observed.nxs': FIXTURE / 'centres.h5', '04-bank.gss': GSAS},
    'gsas-as-hdf5': {'03-bank.h5': GSAS},
    'mixed-text': {'03-different.xy': b'30 100 10\n45 121 11\n60 144 12\n'},
    'powder-with-reflections': {},
    'gsas-only': {'01-powder.gsa': GSAS, '02-powder.gsa': GSAS},
    'raw-folder': {
        '01-powder.raw': GSAS,
        '02-powder.raw': GSAS,
        '03-instrument.raw': b'\0binary RAW',
    },
    'raw-too-few': {'01-powder.raw': GSAS, '02-instrument.raw': b'\0binary RAW'},
    'raw-only-binary': {'01-instrument.raw': b'\0binary RAW'},
    'raw-only-gsas': {'01-powder.raw': GSAS},
    'same-suffix': {
        '01-text.txt': TEXT_PATTERNS['01-first.dat'],
        '02-text.txt': TEXT_PATTERNS['02-second.dat'],
        '03-gsas.txt': GSAS,
    },
    'series-among-files': {'03-series.h5': FIXTURE / 'series_two_theta.h5'},
}
REFLECTION_LISTS = {
    'phase.hkl': b'1 0 0 100.0 2.0\n',
    'phase.int': (
        b'Synthetic FullProf reflections\n(3i4,2f12.4,i4)\n 0.7930  0   0\n'
        b'   1   1   1    194.5677      2.3253   1\n'
    ),
}
HEADER_ONLY = b'# Aborted detector run\nangle intensity uncertainty\n'
RUNS = {
    'run01.xye': TEXT_PATTERNS['01-first.dat'],
    'run02.xye': TEXT_PATTERNS['02-second.dat'],
}
JOINT_FILES = cases.MIXED_CASE_BANK_FILES
REVIEW_FOLDERS = {
    'header-only': {**RUNS, 'run02.xye': HEADER_ONLY},
    'mixed-case': {
        'run01.xye': RUNS['run01.xye'],
        'run02.XYE': RUNS['run02.xye'],
        **REFLECTION_LISTS,
    },
    'joint-runs': JOINT_FILES,
    # Screening leaves one bank. The explicit local selection keeps one bad member.
    'joint-header-only': dict.fromkeys(JOINT_FILES, HEADER_ONLY)
    | {name: rows for name, rows in JOINT_FILES.items() if '.bank1.' in name},
    'joint-explicit-header-only': {**JOINT_FILES, 'run02.bank2.xye': HEADER_ONLY},
    'partial-structures': {
        '01-good.cif': cubic_lbco(3.88),
        '02-truncated.cif': b'data_truncated\n_cell_length_a\n',
    },
}


MEASURED_FOLDER = Path(__file__).resolve().parents[2] / 'fixtures/app_cases/measured_folder'
UNREADABLE_MEASUREMENTS = ('90-aborted.xye', '91-unreadable.dat')
READABLE_MEASUREMENTS = ('01-powder.raw', '02-observed.xye')


def measured_folder(count):
    return {
        leaf: (MEASURED_FOLDER / leaf).read_bytes()
        for leaf in UNREADABLE_MEASUREMENTS + READABLE_MEASUREMENTS[:count]
    }


def measured_index(contents):
    files = [
        {
            'path': leaf,
            'format': Path(leaf).suffix[1:],
            'bytes': len(payload),
            'sha256': digest(payload),
        }
        for leaf, payload in sorted(contents.items())
    ]
    entries = [{'id': 'measurement-folder', 'kind': 'data', 'files': files}]
    return json.dumps({'schema': 'edi-data-index/1', 'entries': entries}).encode()


@pytest.fixture
def online_project(tmp_path, monkeypatch):
    with serve_online_files() as (origin, payloads, requests, _, _):
        monkeypatch.setenv('NO_PROXY', '127.0.0.1')
        monkeypatch.setenv('no_proxy', '127.0.0.1')
        monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
        # A plain index-free directory lists one valid pattern before its GSAS member.
        payloads['/folder/'] = (
            b'<a href="01-good.dat">01-good.dat</a><a href="02-gsas.gss">02-gsas.gss</a>'
        )
        payloads['/folder/01-good.dat'] = b'20 25 5\n35 36 6\n50 49 7\n'
        payloads['/folder/02-gsas.gss'] = GSAS
        payloads['/single/pattern.dat'] = GSAS
        payloads['/replacement/first-gsas.dat'] = GSAS
        payloads['/replacement/first-plain.dat'] = TEXT_PATTERNS['01-first.dat']
        payloads['/replacement/second.dat'] = TEXT_PATTERNS['02-second.dat']
        payloads['/01-bank.gss'] = GSAS
        payloads['/nexus-folder/'] = (
            b'<a href="01-good.nxs">01-good.nxs</a><a href="02-good.h5">02-good.h5</a>'
        )
        for name in ('01-good.nxs', '02-good.h5'):
            payloads[f'/nexus-folder/{name}'] = (FIXTURE / 'centres.h5').read_bytes()
        folders = {
            case: {
                **(
                    {}
                    if case
                    in {
                        'same-suffix',
                        'gsas-only',
                        'raw-folder',
                        'raw-too-few',
                        'raw-only-binary',
                        'raw-only-gsas',
                    }
                    else TEXT_PATTERNS
                ),
                **{
                    leaf: source if isinstance(source, bytes) else source.read_bytes()
                    for leaf, source in extra.items()
                },
                'notes.md': b'Ancillary notes about this measurement folder.\n',
                **(REFLECTION_LISTS if case == 'powder-with-reflections' else {}),
            }
            for case, extra in FOLDER_CASES.items()
        }
        folders.update(REVIEW_FOLDERS)
        for count in range(3):
            case = f'readable-{count}'
            contents = folders[case] = measured_folder(count)
            payloads[f'/index-{case}/index.json'] = measured_index(contents)
            payloads[f'/missing-{case}/'] = ''.join(
                f'<a href="{leaf}">{leaf}</a>' for leaf in ('00-gone.xye', *contents)
            ).encode()
            for leaf, body in contents.items():
                payloads[f'/index-{case}/{leaf}'] = body
                payloads[f'/missing-{case}/{leaf}'] = body
        for case, contents in folders.items():
            folder = tmp_path / case
            folder.mkdir()
            payloads[f'/{case}/'] = ''.join(
                f'<a href="{leaf}">{leaf}</a>' for leaf in contents
            ).encode()
            for leaf, body in contents.items():
                (folder / leaf).write_bytes(body)
                payloads[f'/{case}/{leaf}'] = body
        # The same authored plain pattern is supported even when an earlier link is refused.
        payloads['/01-q.h5'] = (FIXTURE / 'q_without_wavelength.h5').read_bytes()
        payloads['/02-good.dat'] = payloads['/folder/01-good.dat']
        mailbox = tmp_path / 'online-refusal'
        mailbox.mkdir()
        (mailbox / 'web-address-origin').write_text(origin, encoding='utf-8')
        (mailbox / 'folder-paths.json').write_text(
            json.dumps({case: (tmp_path / case).as_uri() for case in folders}),
            encoding='utf-8',
        )
        legacy_links = {}
        for kind, first in (('nexus', '01-q.h5'), ('gsas', '01-bank.gss')):
            legacy = cases.base_project(tmp_path / f'legacy-{kind}')
            for name, leaf in zip(cases.BANKS, (first, '02-good.dat'), strict=True):
                experiment = next((legacy / 'experiments').glob(f'*_{name}.edi'))
                source = experiment.read_text().split('\nloop_\n_data.two_theta\n', 1)[0]
                contents = payloads['/' + leaf]
                experiment.write_text(
                    source
                    + f'\n_data_source.url {origin}/{leaf}\n'
                    + f'_data_source.digest {digest(contents)}\n'
                    + f'_data_source.bytes {len(contents)}\n'
                )
            legacy_links[kind] = {
                'project': legacy.as_uri(),
                'refused': cases.BANKS[0],
                'usable': cases.BANKS[1],
                'leaf': first,
            }
        (mailbox / 'legacy-links.json').write_text(json.dumps(legacy_links), encoding='utf-8')
        with run_online_host(
            mailbox,
            load_groups_only=True,
            session_type='OnlineLoadRefusalSession',
            failure_entries=False,
        ) as qt:
            yield qt, requests, payloads


@pytest.mark.parametrize('storage', ['linked', 'copied', 'copied-separate'])
def test_downloaded_mixed_folder_copies_separately_and_refuses_a_scan(online_project, storage):
    qt, requests, _ = online_project
    qt.check('mixed_download', storage)
    paths = [path for path, _ in requests]
    assert {'/folder/01-good.dat', '/folder/02-gsas.gss'} <= set(paths), (
        'The request reaches both the valid and GSAS files in the actual downloaded folder'
    )
    assert paths.index('/folder/01-good.dat') < paths.index('/folder/02-gsas.gss'), (
        'The valid member is received before the GSAS member in the same folder'
    )


@pytest.mark.parametrize('storage', ['nexus-linked', 'nexus-copied'])
def test_downloaded_folder_refuses_a_scan_of_separate_nexus_files(online_project, storage):
    qt, requests, _ = online_project
    qt.check('folder_refusal', storage)
    assert '/nexus-folder/' in {path for path, _ in requests}, (
        'The refused scan comes from the actual loopback listing of separate NeXus files'
    )


@pytest.mark.parametrize('location', ['local', 'web'])
@pytest.mark.parametrize('organization', ['separate', 'scan'])
@pytest.mark.parametrize(
    'case',
    tuple(
        case
        for case in FOLDER_CASES
        if case
        not in {
            'series-among-files',
            'gsas-only',
            'raw-folder',
            'raw-too-few',
            'raw-only-binary',
            'raw-only-gsas',
        }
    ),
)
def test_mixed_folder_accounts_for_every_measurement(online_project, location, organization, case):
    qt, requests, _ = online_project
    qt.check('mixed_folder', f'{location}-{organization}-{case}')
    if location == 'web':
        paths = {path for path, _ in requests}
        assert f'/{case}/' in paths, 'The address reads the authored folder listing on loopback'
        ignored = {f'/{case}/{leaf}' for leaf in ('notes.md', *REFLECTION_LISTS)}
        assert paths.isdisjoint(ignored), 'Powder folder loading leaves out notes and reflections'
        if case == 'powder-with-reflections' or (
            organization == 'separate'
            and case in {'readable', 'mixed-text', 'with-gsas', 'gsas-as-hdf5', 'same-suffix'}
        ):
            names = (
                FOLDER_CASES[case]
                if case == 'same-suffix'
                else (*TEXT_PATTERNS, *FOLDER_CASES[case])
            )
            expected = {f'/{case}/{leaf}' for leaf in names}
            assert expected <= paths, 'The downloaded folder supplies every readable measurement'


@pytest.mark.parametrize('location', ['local', 'web'])
def test_series_among_files_explains_how_to_load_it(online_project, location):
    qt, requests, _ = online_project
    qt.check('series_among_files', location)
    if location == 'web':
        assert '/series-among-files/03-series.h5' in {path for path, _ in requests}, (
            'The web refusal comes from the actual NeXus series in the folder'
        )


@pytest.mark.parametrize('route', ['local-copied', 'local-linked', 'web-linked', 'joint-local'])
def test_header_only_later_pattern_refuses_without_publication(online_project, route):
    qt, requests, _ = online_project
    qt.check('header_only_pattern', route)
    if route == 'web-linked':
        assert {'/header-only/run01.xye', '/header-only/run02.xye'} <= {
            path for path, _ in requests
        }, 'Both file bodies are fetched; the dialog admits only the one with observations'


@pytest.mark.parametrize('storage', ['copied', 'linked'])
def test_mixed_case_powder_scan_round_trips_with_reflection_lists(online_project, storage):
    qt, _, _ = online_project
    qt.check('mixed_case_reopen', storage)


@pytest.mark.parametrize('variant', ['good', 'late-refusal'])
def test_web_folder_as_joint_series(online_project, variant):
    qt, requests, _ = online_project
    qt.check('web_joint_series', variant)
    folder = 'joint-runs' if variant == 'good' else 'joint-header-only'
    assert {f'/{folder}/{file}' for file in JOINT_FILES} <= {path for path, _ in requests}, (
        'Screening checks every listed bank file before the dialog counts measurements'
    )


@pytest.mark.parametrize('retry', ['identical', 'different-cell'])
def test_partly_refused_web_structure_folder_keeps_address(online_project, retry):
    qt, requests, payloads = online_project
    qt.check('partial_structure_folder')
    assert {f'/partial-structures/{file}' for file in REVIEW_FOLDERS['partial-structures']} <= {
        path for path, _ in requests
    }, 'The actual structure folder delivery attempts both the readable and truncated CIF'
    second = REVIEW_FOLDERS['partial-structures']['01-good.cif'].replace(
        b'data_lbco', b'data_repaired', 1
    )
    payloads['/partial-structures/02-truncated.cif'] = second
    if retry == 'different-cell':
        # Both CIF cells must stay distinct after import into the written model.
        payloads['/partial-structures/01-good.cif'] = cubic_lbco(3.8802)
    first_attempt = len(requests)
    qt.check('repaired_structure_folder', retry)
    assert {f'/partial-structures/{file}' for file in REVIEW_FOLDERS['partial-structures']} <= {
        path for path, _ in requests[first_attempt:]
    }, 'Retrying the same address reads both members of the repaired folder'


def test_linked_series_refuses_both_spellings_of_one_file(tmp_path, online_project):
    qt, _, _ = online_project
    folder = tmp_path / 'duplicate-bank'
    folder.mkdir()
    for leaf, content in JOINT_FILES.items():
        (folder / leaf).write_bytes(content)
    duplicate = folder / 'run02.bank1.XYE'
    if duplicate.exists():
        pytest.skip('The fixture needs a filesystem that can hold both extension spellings')
    duplicate.write_bytes(TEXT_PATTERNS['02-second.dat'])
    (qt.mailbox / 'duplicate-bank-url').write_text(folder.as_uri(), encoding='utf-8')
    qt.check('linked_duplicate_spellings')


def test_joint_fit_of_all_linked_mixed_case_points_retains_its_refusal(tmp_path):
    library = importlib.import_module('edi')
    root = cases.mixed_case_linked_project(tmp_path / 'linked-mixed-case')
    project = library.Project.load(root)
    with pytest.raises(
        (ValueError, RuntimeError),
        match=r'(?is)(?=.*run02\.bank1\.XYE)(?=.*Joint fit)(?=.*Copy data into the project)',
    ):
        project.analysis.fit(verbosity='off')


@pytest.mark.parametrize(('kind', 'leaf'), [('nexus', '01-q.h5'), ('gsas', '01-bank.gss')])
def test_legacy_online_refusal_preserves_the_usable_link(online_project, kind, leaf):
    qt, requests, _ = online_project
    qt.check('partial_recovery', kind)
    assert {f'/{leaf}', '/02-good.dat'} <= {path for path, _ in requests}, (
        'Both legacy links are requested even though the earlier one cannot be read'
    )


def test_single_web_address_copies_a_gsas_pattern_under_another_extension(online_project):
    qt, requests, _ = online_project
    qt.check('single_gsas')
    assert '/single/pattern.dat' in {path for path, _ in requests}, (
        'The copied GSAS observations come from the selected loopback web file'
    )


@pytest.mark.parametrize('location', ['local', 'web', 'web-raw'])
def test_gsas_folder_defaults_to_native_copies(online_project, location):
    qt, requests, _ = online_project
    qt.check('gsas_folder', location)
    if location == 'web':
        assert {'/gsas-only/01-powder.gsa', '/gsas-only/02-powder.gsa'} <= {
            path for path, _ in requests
        }, 'The web folder receives both authored GSAS files'
    if location == 'web-raw':
        expected = {f'/raw-folder/{leaf}' for leaf in FOLDER_CASES['raw-folder']}
        assert expected <= {path for path, _ in requests}, (
            'The downloaded RAW folder checks both GSAS files and the binary file before counting'
        )


@pytest.mark.parametrize('location', ['local', 'web'])
def test_raw_folder_counts_only_measurements_before_refusing(online_project, location):
    qt, requests, _ = online_project
    qt.check('raw_too_few', location)
    if location == 'web':
        expected = {f'/raw-too-few/{leaf}' for leaf in FOLDER_CASES['raw-too-few']}
        assert expected <= {path for path, _ in requests}, (
            'The web route inspects the measured and binary RAW files before refusing the folder'
        )


@pytest.mark.parametrize('first', ['gsas', 'plain'])
def test_new_web_address_supersedes_a_pending_file_check(online_project, first):
    qt, requests, _ = online_project
    qt.check('superseded_address', first)
    paths = [path for path, _ in requests]
    prior, latter = f'/replacement/first-{first}.dat', '/replacement/second.dat'
    assert prior in paths and latter in paths and paths.index(prior) < paths.index(latter), (
        'The first file is downloaded and checked before the second address replaces it'
    )


@pytest.mark.parametrize('kind', ['binary', 'gsas'])
def test_web_folder_with_one_listed_raw_is_still_a_folder(online_project, kind):
    qt, requests, _ = online_project
    qt.check('single_raw_folder', kind)
    folder = f'/raw-only-{kind}/'
    leaf = '01-powder.raw' if kind == 'gsas' else '01-instrument.raw'
    paths = [path for path, _ in requests]
    assert folder in paths and folder + leaf in paths, (
        'The web folder requests its only RAW candidate before deciding what it holds'
    )


@pytest.mark.parametrize('source', ['desktop', 'html', 'indexed'])
@pytest.mark.parametrize('count', [0, 1, 2])
def test_folder_counts_readable_measurements(online_project, source, count):
    qt, requests, _ = online_project
    start = len(requests)
    qt.check('folder_readability', f'{source}-{count}')
    if source == 'desktop':
        return
    prefix = 'index-' if source == 'indexed' else ''
    root = f'/{prefix}readable-{count}/'
    paths = {path for path, _ in requests[start:]}
    assert {root + leaf for leaf in measured_folder(count)} <= paths, (
        'The loader checks the contents of every listed candidate on this route'
    )
    if source == 'indexed':
        assert root + 'index.json' in paths, 'The same candidates come from the web index'
    else:
        assert root in paths, 'The same candidates come from the HTML listing'

        # A listed member returning 404 used to refuse the entire HTML folder.
        missing_root = f'/missing-readable-{count}/'
        start = len(requests)
        qt.check('folder_readability', f'html-missing-{count}')
        missing_paths = {path for path, _ in requests[start:]}
        listed = (missing_root, missing_root + '00-gone.xye')
        expected = {*listed, *(missing_root + leaf for leaf in measured_folder(count))}
        assert expected <= missing_paths, 'Screening continues after the listed 404'
