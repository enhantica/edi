"""The linked test apps take the engine the app was built with, whatever folder names it."""

import importlib
import json
import sys
from pathlib import Path

import pytest

from tests.fixtures.scan_app import harness, link_probe
from tests.fixtures.scan_app.build_probe import fingerprint
from tests.fixtures.thread_selector import link as selector

LIBRARY = 'lib/libcrysta_core.a'
CONFIG = 'lib/cmake/crysta/crystaConfig.cmake'
PINNED = 'FETCHCONTENT_SOURCE_DIR_GUI_COMPONENTS:PATH='


class HostReachedError(Exception):
    """The scan host's own compilation, which these tests leave out."""


def unpacked(folder, changed=None):
    """An engine package, with one file changed or added."""
    held = {LIBRARY: 'engine', CONFIG: 'config', 'include/crysta/fit.hpp': 'header'}
    for name, text in (held | (changed or {})).items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    return folder


def prefix(folder, package):
    """A folder of links to a package's entries, as tools/ci/build-crysta.sh makes one."""
    folder.mkdir()
    for entry in package.iterdir():
        (folder / entry.name).symlink_to(entry)
    (folder / '.crysta-sha').write_text('a commit\n')
    return folder


def app_build(root, engine, gui=''):
    """The files of a finished app build that the linkers read. Its link writes down its words."""
    native = root / 'app-build'
    native.mkdir()
    (native / 'CMakeCache.txt').write_text(
        f'CMAKE_HOME_DIRECTORY:INTERNAL={root}\n'
        f'crysta_DIR:PATH={engine / "lib/cmake/crysta"}\n{PINNED}{gui}\n'
    )
    (native / 'compile_commands.json').write_text('[]')
    (native / 'record.py').write_text(
        'import sys\nopen(sys.argv[sys.argv.index("-o") + 1], "w").write("\\n".join(sys.argv))\n'
    )
    words = f'{sys.executable} record.py {selector.MAIN} -o app/edi_app app/libedi_app_module.a'
    (native / 'build.ninja').write_text(
        f'rule link\n  command = : && {words} core/libedi_core.a {engine / LIBRARY} && :\n'
        'build edi_app: link\n'
    )
    return native


@pytest.fixture
def linked_selector(tmp_path, monkeypatch):
    """Link the selector app without compiling anything, and give the words of its link."""

    def observed_sources(_root, output, *_):
        for name in ('objects', 'source', 'engine', 'engine-source'):
            (output / name).mkdir()
        return {'dependencies': {}}

    def library(app, made, _objects):
        return app.output / 'objects' / f'observed-{Path(made).name}'

    monkeypatch.setattr(selector, 'observed_sources', observed_sources)
    monkeypatch.setattr(selector, 'engine_objects', lambda *_: ['fill.o', 'engine_observer.o'])
    monkeypatch.setattr(selector, 'qml_object', lambda _: 'preferences.o')
    monkeypatch.setattr(selector, 'write_receipt', lambda *_: None)
    monkeypatch.setattr(link_probe.AppBuild, 'compile', lambda _, made, *__: made + '.observed')
    monkeypatch.setattr(link_probe.AppBuild, 'library', library)

    def run(native, engine):
        output = tmp_path / 'selector'
        selector.link(tmp_path, native, output, engine, tmp_path, handed_on=True)
        receipt = json.loads((output / 'receipt.json').read_text())
        return (output / 'edi_app').read_text().split('\n'), receipt

    return run


@pytest.fixture
def linked_scan_host(tmp_path, monkeypatch):
    """Run the scan host's linker up to its first compilation."""

    def reached(*_):
        raise HostReachedError

    monkeypatch.setattr(link_probe, 'sdk_inputs', lambda *_: {})
    monkeypatch.setattr(link_probe, 'snapshot', lambda _, output, __: (output, {}))
    monkeypatch.setattr(link_probe, 'observed_object', lambda *_: ())
    monkeypatch.setattr(link_probe, 'link_host', reached)
    return lambda native, engine: link_probe.link(
        tmp_path, native, tmp_path / 'scan', engine, tmp_path
    )


def test_one_engine_behind_two_folders_is_accepted_and_replaced(
    tmp_path, linked_selector, linked_scan_host
):
    package = unpacked(tmp_path / 'package')
    of_app, given = (prefix(tmp_path / name, package) for name in ('prefix-app', 'prefix'))
    native = app_build(tmp_path, of_app)

    words, receipt = linked_selector(native, given)
    engines = [word for word in words if word.endswith('libcrysta_core.a')]
    assert engines == [str(tmp_path / 'selector/objects/observed-libcrysta_core.a')], (
        "The app links the observed engine in place of the app build's own"
    )
    assert 'engine_observer.o' in words, 'The observer of the engine is linked as well'
    assert receipt['dependencies']['gui'] == {'selected': False}, (
        "An app with the pinned GUI library is handed on, though CMake's cache names the choice"
    )
    with pytest.raises(HostReachedError):
        linked_scan_host(native, given)


def test_an_equal_copy_of_the_engine_is_accepted(tmp_path, linked_selector):
    of_app, given = (
        prefix(tmp_path / f'prefix-{name}', unpacked(tmp_path / name)) for name in ('one', 'two')
    )
    words, _ = linked_selector(app_build(tmp_path, of_app), given)
    assert str(of_app / LIBRARY) not in words, "The app build's own engine is not linked"


@pytest.mark.parametrize(
    'changed',
    [{LIBRARY: 'ENGINE'}, {'include/crysta/fit.hpp': 'HEADER'}, {'include/crysta/new.hpp': ''}],
    ids=['library', 'header', 'one-more-file'],
)
def test_another_engine_is_refused(tmp_path, linked_selector, linked_scan_host, changed):
    of_app = prefix(tmp_path / 'prefix-app', unpacked(tmp_path / 'package'))
    given = prefix(tmp_path / 'prefix', unpacked(tmp_path / 'other', changed))
    native = app_build(tmp_path, of_app)
    for linked in (linked_selector, linked_scan_host):
        with pytest.raises(RuntimeError, match='must use the engine the app was built with'):
            linked(native, given)
    assert not [name for name in ('selector', 'scan') if (tmp_path / name).exists()], (
        "A link that stops leaves no half-made folder beside the files the app's artifact packs"
    )


def test_an_app_with_a_chosen_gui_library_is_not_handed_on(tmp_path, linked_selector):
    engine = prefix(tmp_path / 'prefix-app', unpacked(tmp_path / 'package'))
    native = app_build(tmp_path, engine, gui=tmp_path / 'gui')
    with pytest.raises(RuntimeError, match='pinned GUI library'):
        linked_selector(native, engine)


def test_a_finished_scan_host_is_stored_without_the_engine_source_and_still_used(
    tmp_path, monkeypatch
):
    commit = 'a' * 40
    source = tmp_path / 'engine-source'
    held = {
        'CMakeLists.txt': 'add_library(core\n    src/core/parallel_fill.cpp\n)\n',
        'pyproject.toml': '[project]\n',
        'CRYSTA_SOURCE_SHA': commit,
        'src/core/parallel_fill.cpp': 'int parallel_fill();\n',
        'lib/crysta/__init__.py': 'from crysta._bootstrap import the_whole_engine_surface\n',
    }
    manifest = json.dumps({'source_sha': commit})
    package = unpacked(tmp_path / 'package', {'share/crysta-sdk/manifest.json': manifest})
    engine = prefix(tmp_path / 'prefix', package)
    (engine / '.crysta-sha').write_text(commit)
    unpacked(source, held)

    def made(path, text='made'):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path

    def snapshot(root, output, _fixture):
        made(output / 'source.tar')
        return made(output / 'source/copy').parent, fingerprint(root)

    def link_host(app, _observed, faults):
        made(faults)
        made(app.output / 'objects/one.o')
        return made(app.output / 'scan_app_probe'), made(app.output / 'easydiffraction')

    def reference(output, _sdk, engine_source):
        for name in ('reference-project', 'reference-build'):
            (output / name).mkdir()
        python = (engine_source / 'lib/crysta/__init__.py').read_text()
        made(output / 'reference/package/crysta/__init__.py', python)
        return made(output / 'reference/package/crysta/_crysta.abi3.so').parents[1]

    monkeypatch.setattr(link_probe, 'snapshot', snapshot)
    monkeypatch.setattr(link_probe, 'observed_object', lambda *_: ())
    monkeypatch.setattr(link_probe, 'link_host', link_host)
    monkeypatch.setattr(link_probe, 'reference', reference)
    output = tmp_path / 'scan'
    link_probe.link(link_probe.ROOT, app_build(tmp_path, engine), output, engine, source)

    monkeypatch.syspath_prepend(link_probe.ROOT / 'tools/ci')
    lines = [line.strip() for text in held.values() for line in text.encode().splitlines()]
    known = importlib.import_module('source_lists').Source(lines)
    quoting = [
        path.relative_to(output).as_posix()
        for path in output.rglob('*')
        if path.is_file() and known.quoted_in(path.read_bytes())
    ]
    assert not quoting, 'The run stores this folder, so no file in it quotes the engine source'

    monkeypatch.setenv('EDI_SCAN_APP_PROBE_RECEIPT', str(output / 'receipt.json'))
    monkeypatch.delenv('EDI_SCAN_APP_SDK', raising=False)
    monkeypatch.setattr(harness, 'crysta_reference_prefix', lambda: engine)
    monkeypatch.setattr(harness, 'crysta_reference_source', lambda: source)
    scratch = tmp_path / 'scratch'
    scratch.mkdir()
    used = harness.Harness(scratch).reference_package / 'crysta'
    assert {path.name: path.read_text() for path in used.iterdir()} == {
        '__init__.py': held['lib/crysta/__init__.py'],
        '_crysta.abi3.so': 'made',
    }, "The scan tests read the linked binding with the engine source's own Python files"
