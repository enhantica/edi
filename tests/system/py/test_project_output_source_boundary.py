"Every new project-output primitive is rejected outside the shared helper."

import hashlib
import json
from collections import Counter
from pathlib import Path

import pytest

from tests.system.py import project_output_source_scan
from tests.system.py.project_output_source_scan import (
    cpp_tokens,
    cpp_violations,
    found_calls,
    python_violations,
    recorded_cpp_sites,
    recorded_python_site,
    scan,
)

ROOT = Path(__file__).resolve().parents[3]
CPP = [
    'std::ofstream out(path);',
    'using Sink = std::ofstream; Sink out(path);',
    'std::basic_ofstream<char> out(path);',
    'std::fstream out(path, std::ios::out);',
    'file.open(path, std::ios::app);',
    '::open(path, O_WRONLY | O_CREAT, 0600);',
    '_wopen(path, _O_WRONLY | _O_CREAT, 0600);',
    'FILE* f = fopen(path, "wb");',
    'auto fn = ::fopen; fn(path, "a");',
    'auto fn = ::open; fn(path, flags);',
    '::write(fd, data, size);',
    '::pwrite(fd, data, size, offset);',
    'fs::resize_file(path, 0);',
    '::unlinkat(fd, path, 0);',
    '::fwrite(data, 1, size, file);',
    'fs::remove(path);',
    'fs::remove_all(path);',
    'std::filesystem::rename(from, to);',
    'namespace alias = std::filesystem; alias::copy_file(a,b);',
    'namespace other = std::filesystem; other::copy(a,b);',
    'namespace output = std::filesystem; output::copy_file(a,b);',
    'using std::filesystem::remove; remove(path);',
    'auto fn = std::filesystem::rename; fn(from,to);',
    'QSaveFile file(path);',
    'file.open(QIODevice::WriteOnly);',
    'QFile::remove(path);',
    '#define PUBLISH(a,b) std::filesystem::rename(a,b)',
]
PYTHON = [
    'os.open(path, os.O_WRONLY | os.O_CREAT)',
    'shutil.move(source, target)',
    'path.symlink_to(target)',
    'path.hardlink_to(target)',
    'path.write_text(text)',
    'path.write_bytes(body)',
    'path.open("a")',
    'open(path, "wb")',
    'path.unlink()',
    'path.rename(target)',
    'path.replace(target)',
    'path.mkdir()',
    'shutil.copyfile(source, target)',
    'shutil.copytree(source, target)',
    'os.remove(path)',
    'from os import rename as move\nmove(source, target)',
    'sink = path.write_bytes\nsink(body)',
    'append = path.open\nappend("a")',
]


# These write into the open project with the file system's own calls, which ADR-0039 forbids: the
# undo of an assistant's trial, the copies of measured files into a scan, and the assistant's work
# report. The first test stays red until they use the engine's; the second refuses any other.
FAULTS = {
    'app/src/assistant_work_report.cpp': {
        ('writeCandidate', '::write'): 1,
        ('removeOldReport', '::unlinkat'): 1,
        ('removeStagedFiles', '::unlinkat'): 2,
        ('publishFile', 'O_RDWR'): 1,
        ('publishFile', 'O_CREAT'): 1,
        ('publishFile', '::unlinkat'): 1,
    },
    'app/src/fit_view_model.cpp': {
        ('FitViewModel::restoreTrialFiles', 'QFile::remove'): 1,
        ('FitViewModel::restoreTrialFiles', 'QSaveFile'): 1,
        ('FitViewModel::restoreTrialFiles', 'QIODevice::WriteOnly'): 1,
        ('FitViewModel::restoreTrialFiles', 'file.write'): 1,
    },
    'app/src/project_view_model.cpp': {
        ('ProjectViewModel::linkSeriesFileAsScan', 'std::filesystem::create_directories'): 1,
        ('ProjectViewModel::linkSeriesFileAsScan', 'std::filesystem::copy_file'): 1,
    },
    'core/src/adapter.cpp': {('copy_scan_file', 'fs::copy_file'): 1},
    'core/src/series_files.cpp': {('write_plain_copy', 'std::ofstream'): 1},
}
# The classes of ADR-0039, each with the words that name it there.
CLASSES = {
    'settings': "the app's own settings, configuration and run log",
    'temporary copies': 'the temporary copies it opens',
    'browser files': "the browser's virtual files",
    'demo captures': "the demo's captures",
    'save scratch': 'the scratch folder a save prepares',
    'project archive': 'the project archive',
    'recovery copies': 'recovery copies',
    'data cache': 'the data cache',
    'export': 'an export',
    "the assistant's folders": "the assistant's folders",
}


def beyond_known_faults(root, found_by_name=None):
    left = Counter({
        (name, f'{function}: {call}'): count
        for name, calls in FAULTS.items()
        for (function, call), count in calls.items()
    })
    return list((Counter(scan(root, found_by_name)) - left).elements())


@pytest.fixture(scope='module')
def production_calls():
    return found_calls()


def test_project_output_sources_use_only_shared_output_helpers(production_calls):
    found = scan(ROOT, production_calls)
    assert not found, (
        'All project-output writes, appends, removals, renames and copies '
        'must pass through the explicit shared-helper allow-list: '
    ) + repr(found)


def test_no_writer_joins_the_known_faults(production_calls):
    found = beyond_known_faults(ROOT, production_calls)
    assert not found, (
        'A new file writer uses the output functions of the engine, or has an entry in '
        f'file_writers.json with its class from ADR-0039: {found}'
    )


def test_a_new_call_beside_a_known_fault_is_refused(production_calls):
    for name, calls in FAULTS.items():
        function, call = next(iter(calls))
        for added in ((function, call), (function, 'fs::remove'), ('another', call)):
            changed = {name: [*production_calls[name], added]}
            assert f'{added[0]}: {added[1]}' in [
                problem for _, problem in beyond_known_faults(ROOT, changed)
            ], 'A known fault admits neither one more call nor another function'


@pytest.mark.parametrize('source', CPP, ids=[f'native-{i:02d}' for i in range(len(CPP))])
def test_every_native_output_primitive_and_alias_is_refused(source):
    assert cpp_violations(source), (
        'The mechanical source gate must reject each raw C++, C, '
        'filesystem, stream, Qt and alias spelling outside the helper'
    )


@pytest.mark.parametrize('source', PYTHON, ids=[f'python-{i:02d}' for i in range(len(PYTHON))])
def test_every_python_output_primitive_and_alias_is_refused(source):
    assert python_violations(source), (
        'The mechanical source gate must reject every raw Python file '
        'mutation and imported or assigned callable alias'
    )


@pytest.mark.parametrize(
    'source',
    [
        '#include <fstream>\nstd::ifstream in(path);',
        'auto text = "std::ofstream out(path)"; // fs::remove(path);',
        '/* fs::rename(from,to); */ crysta::output::copy_file(a,b);',
        'namespace safe = crysta::output; safe::copy_file(a,b);',
        '::open(path, O_RDONLY);',
        'fopen(path, "rb");',
        ('std::fprintf(stderr, "%s", text); std::fputs(text, stdout); std::fflush(stderr);'),
    ],
    ids=[
        'input-stream',
        'literal',
        'comment',
        'helper-alias',
        'read-open',
        'read-fopen',
        'diagnostics',
    ],
)
def test_reads_comments_literals_diagnostics_and_helper_calls_remain_valid(source):
    assert not cpp_violations(source), (
        'Read-only input, text literals, diagnostics and calls to the '
        'declared shared helper remain valid'
    )


@pytest.mark.parametrize(
    'source',
    [
        'path.read_text()',
        'path.open("rb")',
        'text.replace("a", "b")',
        'sys.stderr.write("diagnostic")',
    ],
    ids=['read-text', 'read-open', 'text-replacement', 'diagnostics'],
)
def test_python_read_and_diagnostic_controls_remain_valid(source):
    assert not python_violations(source), (
        'Python read-only input, string replacement and standard '
        'diagnostics remain outside project file mutation'
    )


def test_new_output_source_is_scanned_and_only_the_named_helper_is_allowed(tmp_path):
    contract = json.loads((ROOT / 'tests/fixtures/project_output/contract.json').read_text())
    for name in contract['project_output']:
        path = tmp_path / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('')
    helper = tmp_path / contract['helpers'][0]
    helper.parent.mkdir(parents=True, exist_ok=True)
    helper.write_text(
        'path.write_bytes(body)' if helper.suffix == '.py' else 'std::ofstream out(path);'
    )
    assert not scan(tmp_path), 'The exact declared shared helper owns raw output operations'
    fresh = tmp_path / contract['roots'][0] / 'new_project_writer.cpp'
    fresh.parent.mkdir(parents=True, exist_ok=True)
    fresh.write_text('std::ofstream out(path);')
    assert any(name.endswith('new_project_writer.cpp') for name, _ in scan(tmp_path)), (
        'Adding a new production source cannot escape the output scan through an unlisted filename'
    )
    helper.with_name('project_output_extra.cpp').write_text('std::ofstream out(path);')
    assert any(name.endswith('project_output_extra.cpp') for name, _ in scan(tmp_path)), (
        'The helper allow-list is exact rather than a filename-prefix exemption'
    )


def test_user_selected_result_exception_cannot_hide_an_additional_writer():
    source = 'void write_results(Args args) { std::ofstream out(args.out); }'
    assert not cpp_violations(source, {'write_results'}), (
        'The existing user-selected result stream remains outside project output'
    )
    escaped = source[:-1] + ' std::ofstream extra(project); }'
    assert cpp_violations(escaped, {'write_results'}), (
        'The result exception covers only its exact user-output open '
        'and cannot exempt another writer in that function'
    )
    shorten = 'values.erase(std::remove(values.begin(), values.end(), value), values.end());'
    assert not cpp_violations(shorten), 'The three-argument standard algorithm mutates a list'
    assert cpp_violations(shorten + ' std::remove(path);') == ['remove'], (
        'The one-argument file removal stays forbidden next to a legitimate list mutation'
    )
    assert cpp_violations('std::remove(path<int, char, short>());') == ['remove'], (
        'Commas inside a template do not turn one filesystem path into three arguments'
    )
    assert cpp_violations('fs::remove(path, error);') == ['remove'], (
        'A filesystem removal with an error output remains a file operation'
    )
    assert not cpp_violations('Q_INVOKABLE QString remove(int row);'), (
        'The Qt model declares its row edit independently of file removal'
    )
    assert cpp_violations(
        'QString AliasListModel::remove(int row) { QFile::remove(path); return {}; }'
    ) == ['remove'], 'A row edit may be declared, and its body still rejects raw file removal'


def test_output_contract_keeps_its_exact_scope_and_helper_allow_list():
    folder = ROOT / 'tests/fixtures/project_output'
    contract = json.loads((folder / 'contract.json').read_text())
    assert contract == {
        'roots': ['core/src', 'app/src', 'lib/edi', 'core/include'],
        'project_output': [
            'core/src/report_save.cpp',
            'app/src/scan_session.cpp',
            'lib/edi/__init__.py',
            'lib/edi/__main__.py',
        ],
        'helpers': ['lib/edi/_project_output.py'],
        'namespace': 'crysta::output',
    }, (
        'The source boundary retains its reviewed roots, project '
        'outputs and exact helper allow-list'
    )
    # Regression pin for the historical inventory; it does not select scanned files.
    assert (
        hashlib.sha256((folder / 'source_inventory.json').read_bytes()).hexdigest()
        == '266697d5c28e3cfb9528bbbb173d45325af3203f287a77942d31b97baad604c3'
    ), 'The historical inventory stays unchanged and grants no filename exemption'


@pytest.mark.parametrize('language', ['native', 'python'])
@pytest.mark.parametrize(
    'location', ['existing-nonwriter', 'existing-allowed', 'declared-writer', 'new-source']
)
def test_additions_in_every_production_source_reach_the_scan(tmp_path, language, location):
    contract = json.loads((ROOT / 'tests/fixtures/project_output/contract.json').read_text())
    for name in contract['project_output']:
        path = tmp_path / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('')
    engine = 'src/core' in contract['roots']
    choices = (
        {
            'existing-nonwriter': 'src/core/model.cpp' if engine else 'core/src/adapter.cpp',
            'existing-allowed': 'src/core/fit.cpp' if engine else 'app/src/engine_setup.cpp',
            'declared-writer': contract['project_output'][0],
            'new-source': contract['roots'][0] + '/new_raw_writer.cpp',
        }
        if language == 'native'
        else {
            'existing-nonwriter': 'lib/crysta/_bootstrap.py'
            if engine
            else 'lib/edi/verification.py',
            'existing-allowed': 'lib/crysta/_bootstrap.py'
            if engine
            else 'lib/edi/verification.py',
            'declared-writer': 'lib/crysta/__init__.py' if engine else 'lib/edi/__init__.py',
            'new-source': 'lib/crysta/new_raw_writer.py'
            if engine
            else 'lib/edi/new_raw_writer.py',
        }
    )
    name = choices[location]
    path = tmp_path / name
    path.parent.mkdir(parents=True, exist_ok=True)
    original = ROOT / name
    path.write_text(original.read_text() if original.exists() else '')
    if language == 'python' and location == 'existing-allowed':
        with path.open('a') as stream:
            stream.write('\nimport sys\ndef diagnostic():\n    sys.stderr.write("diagnostic")\n')
    assert not beyond_known_faults(tmp_path), (
        'Existing legitimate operations remain admitted before adding a raw writer'
    )
    with path.open('a') as stream:
        stream.write(
            '\nvoid added_writer() { std::ofstream extra(path); }\n'
            if language == 'native'
            else '\ndef added_writer(path):\n    path.write_bytes(b"new project output")\n'
        )
    assert any(found == name for found, _ in beyond_known_faults(tmp_path)), (
        'A raw native or Python writer added to an existing non-writer, '
        'an allowed operation holder, a declared writer or a new source must be refused'
    )


@pytest.mark.parametrize(
    'source_name',
    sorted({
        item['source']
        for item in json.loads(
            (ROOT / 'tests/fixtures/project_output/non_project_operations.json').read_text()
        )
    }),
)
def test_operation_exceptions_are_bounded_and_cannot_hide_a_second_write(tmp_path, source_name):
    folder = ROOT / 'tests/fixtures/project_output'
    operations = json.loads((folder / 'non_project_operations.json').read_text())
    contract = json.loads((folder / 'contract.json').read_text())
    for name in contract['project_output']:
        path = tmp_path / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('')
    path = tmp_path / source_name
    path.parent.mkdir(parents=True, exist_ok=True)
    original = (ROOT / source_name).read_text()
    path.write_text(original)
    assert not beyond_known_faults(tmp_path), (
        'The bounded existing config, log, scratch and non-file operations remain admitted'
    )
    path.write_text(original + '\nvoid additional_write() { std::ofstream extra(path); }\n')
    assert any(found == source_name for found, _ in beyond_known_faults(tmp_path)), (
        'Every file containing an operation exception still rejects an additional raw writer'
    )
    selected = next(item for item in operations if item['source'] == source_name)
    path.write_text(original + '\n' + (selected['context'] + ';\n') * (selected['limit'] + 1))
    assert any(found == source_name for found, _ in beyond_known_faults(tmp_path)), (
        'An identical allowed operation repeated beyond its reviewed occurrence count is refused'
    )


def test_operation_catalog_retains_each_reviewed_bounded_exception():
    folder = ROOT / 'tests/fixtures/project_output'
    operations = json.loads((folder / 'non_project_operations.json').read_text())
    assert all(
        set(item) == {'name', 'source', 'context', 'offset', 'limit'}
        and item['name']
        and item['context']
        and 0 < item['limit'] < 20
        for item in operations
    ), 'Every exception names an operation, exact context and finite occurrence count'
    assert (
        hashlib.sha256((json.dumps(operations[:-4], indent=2) + '\n').encode()).hexdigest()
        == '7ddd266f8228a6e6c034d5e37d0b392faad08d0a0b4ecee7a0dfdf0ed4979dff'
    ), 'The reviewed historical operation catalog retains every exact bounded exception'
    extensions = json.loads(
        (ROOT / 'tests/fixtures/project_save/membership-extensions.json').read_text()
    )
    assert operations[-4:] == extensions and len(extensions) == 4, (
        'Only the four exact single-crystal row-membership sites extend the operation catalog'
    )
    assert all(
        item['source'] == 'core/include/edi/model.hpp' and item['limit'] == 1
        for item in extensions
    ), 'Row-membership additions admit one reviewed occurrence each in the existing model header'
    review = json.loads((folder / 'source_boundary_review.json').read_text())
    assert all(not group['decision'] for group in review['native']), (
        'The added receipts admit only non-file operations until an approved writer owns its path'
    )
    info = next(group for group in review['native'] if group['source'] == 'app/src/app_info.cpp')
    memory_png = next(entry for entry in info['sites'] if 'buffer . open' in entry[2])
    repeated = ';\n'.join([memory_png[2]] * (memory_png[1] + 1))
    allowed = recorded_cpp_sites(cpp_tokens(repeated), [memory_png])
    extra = [word for index, word in cpp_violations(repeated, sites=True) if index not in allowed]
    assert extra == ['WriteOnly'], (
        'A repeated open beyond the reviewed in-memory PNG occurrence is still reported'
    )
    disk_png = memory_png[2].replace('QBuffer buffer ( & data )', 'QFile buffer ( path )')
    disk_receipt = recorded_cpp_sites(cpp_tokens(disk_png), [memory_png])
    assert disk_png != memory_png[2] and not disk_receipt, (
        'The PNG receipt requires the memory buffer declaration before the write'
    )
    assert 'WriteOnly' in cpp_violations(disk_png), (
        'Switching the PNG receiver to a filesystem file remains a reported write'
    )
    python = review['python'][0]
    original = python['function']
    assert recorded_python_site(original, python) in python_violations(original), (
        'The reviewed Python body admits only its own list removal'
    )
    changed = original.replace('rows = list(self)', 'rows = filesystem')
    assert recorded_python_site(changed, python) is None and python_violations(changed), (
        'A changed receiver cannot inherit the in-memory Python list exception'
    )


def writer_table():
    return json.loads((ROOT / 'tests/fixtures/project_output/file_writers.json').read_text())


def test_every_admitted_writer_names_its_function_and_a_class_of_the_decision():
    table = writer_table()
    assert all(
        set(entry) == {'source', 'function', 'class', 'calls'} and entry['class'] in CLASSES
        for entry in table['file_writers']
    ), 'A file writer is admitted by its file, its function and one class of ADR-0039'
    assert all(set(entry) == {'source', 'function', 'calls'} for entry in table['no_file']), (
        'A call that touches no file has no class'
    )
    decision = ' '.join(
        next((ROOT / 'docs/dev/adrs').glob('0039-*.md')).read_text(encoding='utf-8').split()
    )
    missing = [words for words in CLASSES.values() if words not in decision]
    assert not missing, (
        f'ADR-0039 names each class of writers that is no project output: {missing}'
    )
    faults = {
        (entry['source'], entry['function'])
        for entries in table.values()
        for entry in entries
        if entry['function'] in {function for function, _ in FAULTS.get(entry['source'], ())}
    }
    assert not faults, f'A writer into the open project has no entry: {faults}'


def test_the_writer_table_has_no_room_for_another_call(production_calls):
    found = {name: Counter(calls) for name, calls in production_calls.items()}
    spare = [
        (entry['source'], entry['function'], call)
        for entry in writer_table()['file_writers']
        for call, count in entry['calls'].items()
        if found.get(entry['source'], Counter())[entry['function'], call] != count
    ]
    assert not spare, f'A writer that is gone takes its entry with it: {spare}'


def test_an_admitted_class_admits_only_the_listed_calls_of_its_function(tmp_path, monkeypatch):
    name = 'core/src/linked_data.cpp'
    listed = 'void keep() { std::ofstream out(cache); }\n'
    calls = Counter({('keep', 'std::ofstream'): 1})
    monkeypatch.setattr(project_output_source_scan, 'admitted_calls', lambda _path: {name: calls})
    for other in json.loads((ROOT / 'tests/fixtures/project_output/contract.json').read_text())[
        'project_output'
    ]:
        (tmp_path / other).parent.mkdir(parents=True, exist_ok=True)
        (tmp_path / other).write_text('')
    path = tmp_path / name
    path.write_text(listed)
    assert not scan(tmp_path), 'The listed call of the listed function is admitted'
    for changed, refused in {
        listed.replace('}', 'std::ofstream more(project); }'): 'keep: std::ofstream',
        listed.replace('}', 'fs::remove(project); }'): 'keep: fs::remove',
        listed + 'void other() { std::ofstream out(project); }': 'other: std::ofstream',
        listed + 'std::ofstream out(project);': 'outside any function: std::ofstream',
    }.items():
        path.write_text(changed)
        assert scan(tmp_path) == [(name, refused)], (
            'One more call, another call, another function or none is refused beside an entry'
        )
    path.write_text(listed)
    path.with_name('another.cpp').write_text(listed)
    assert scan(tmp_path) == [('core/src/another.cpp', 'keep: std::ofstream')], (
        'An entry admits nothing in another file'
    )


def test_a_digit_separator_hides_no_file_operation():
    source = "auto a = 4'000'000; fs::remove(path); auto b = 1'000;"
    assert cpp_violations(source) == ['remove'], (
        'The quotes in a number are no character literal around the code between them'
    )
