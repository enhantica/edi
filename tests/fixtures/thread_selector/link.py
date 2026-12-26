"""The desktop selector app, linked from the app and the engine the run has already built.

    python -m tests.fixtures.thread_selector.link --native build/app --output FOLDER \\
        --sdk build/crysta-prefix --engine-source build/crysta-src

build.py compiles a second engine and a second app. The observers change a dozen engine sources,
three of the app's own and one QML file: only these are compiled again here, and take the place of
their objects in copies of the build's libraries.
"""

import argparse
import hashlib
import json
import re
import shlex
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from tests.fixtures.app_environment.closure import validate_dependencies
from tests.fixtures.scan_app.build_probe import validate_current_inputs
from tests.fixtures.scan_app.link_probe import (
    CORE,
    CORE_LIBRARY,
    MODULE_LIBRARY,
    AppBuild,
    same_files,
    whole_or_absent,
    workers,
)
from tests.fixtures.thread_selector.build import observed_sources, write_receipt

ROOT = Path(__file__).resolve().parents[3]
MAIN = 'app/CMakeFiles/edi_app.dir/main.cpp.o'
SESSION = 'app/CMakeFiles/edi_app_module.dir/src/session.cpp.o'
QML = 'app/qml/Globals/Preferences.qml'
QML_SOURCE = 'app/.rcc/qmlcache/edi_app_module_qml_Globals_Preferences_qml.cpp'
QML_OBJECT = 'app/CMakeFiles/edi_app_module.dir/' + QML_SOURCE.removeprefix('app/') + '.o'
HEADER = re.compile(r'#include "(?:[\w./]*/)?parallel\.hpp"')


def engine_objects(engine: Path, build: Path) -> list[Path]:
    """The engine's observed objects: the readers of the fill, its setting and the observer."""
    readers = [path for path in (engine / 'src').rglob('*.?pp') if HEADER.search(path.read_text())]
    if headers := [path.name for path in readers if path.suffix == '.hpp']:
        raise RuntimeError(f'{headers} include the observed fill: their readers change as well')
    observer = engine / 'tests/fixtures/thread_selector/engine_observer.cpp'
    changed = [*readers, engine / 'src/core/threading.cpp', observer]
    options = ['-DCMAKE_BUILD_TYPE=Release', '-DCRYSTA_CXX_PACKAGE=ON', '-DCRYSTA_LTO=OFF']
    options += ['-DCRYSTA_OPENMP=ON', '-DCMAKE_DISABLE_FIND_PACKAGE_doctest=ON']
    options += ['-DCMAKE_CXX_COMPILER_LAUNCHER=ccache']
    subprocess.run(
        ['cmake', '-S', str(engine), '-B', str(build), '-G', 'Ninja', *options], check=True
    )
    names = [
        f'CMakeFiles/crysta_core.dir/{path.relative_to(engine).as_posix()}.o' for path in changed
    ]
    subprocess.run(
        ['cmake', '--build', str(build), '-j', workers(), '--target', *names], check=True
    )
    return [build / name for name in names]


def qml_object(app: AppBuild) -> Path:
    """The observed QML file, compiled as the build compiles its own."""
    said = subprocess.check_output(
        ['ninja', '-C', str(app.native), '-t', 'commands', QML_SOURCE], text=True
    )
    command = shlex.split(said.splitlines()[-1])
    command = command[len(command) - command[::-1].index('&&') :] if '&&' in command else command
    made = app.output / 'objects' / Path(QML_SOURCE).name
    made.parent.mkdir(parents=True, exist_ok=True)
    own = [at for at, arg in enumerate(command) if arg.endswith('/' + QML)]
    if not own or '-o' not in command:
        raise RuntimeError(f'The app build does not compile {QML} as expected')
    command[own[-1]] = str(app.source / QML)
    command[command.index('-o') + 1] = str(made)
    subprocess.run(command, cwd=app.native / 'app', check=True)
    return app.compile(QML_OBJECT, file=made)


def link(
    root: Path, native: Path, output: Path, sdk: Path, engine_source: Path, *, handed_on: bool
) -> dict:
    """Link the observed app and write the receipt the selector tests read."""
    paths = [path.resolve() for path in (root, native, output, sdk, engine_source)]
    with whole_or_absent(paths[2]):
        return link_into(*paths, handed_on=handed_on)


def link_into(
    root: Path, native: Path, output: Path, sdk: Path, engine_source: Path, *, handed_on: bool
) -> dict:
    receipt = observed_sources(root, output, sdk, engine_source)
    app = AppBuild(native, output / 'source', output)
    if not same_files(app.sdk, sdk):
        raise RuntimeError('The selector app must use the engine the app was built with')
    observer = app.source / 'tests/fixtures/thread_selector/observe.cpp'
    with ThreadPoolExecutor(int(workers())) as pool:
        own = [pool.submit(app.compile, MAIN), pool.submit(app.compile, SESSION, None, observer)]
        adapter = pool.submit(app.compile, f'{CORE}adapter.cpp.o')
        qml = pool.submit(qml_object, app)
        own, adapter, qml = [job.result() for job in own], adapter.result(), qml.result()
    engine = engine_objects(output / 'engine-source', output / 'engine')
    libraries = {
        MODULE_LIBRARY: app.library(MODULE_LIBRARY, [qml]),
        CORE_LIBRARY: app.library(CORE_LIBRARY, [adapter]),
        str(app.engine_library): app.library(app.engine_library, engine[:-1]),
    }
    executable = output / 'edi_app'
    # The observer is no part of the engine's library: it goes in by itself.
    app.link('edi_app', executable, libraries, [*own, engine[-1]], MAIN)
    receipt.update(backend='desktop', executable=str(executable))
    write_receipt(root, output, sdk, engine_source, receipt)
    if handed_on:
        # The job that reads this has no app build, so it sees no selected GUI library: said only
        # of a build that took the pinned one, whose archive CMake checked.
        if app.selected_gui:
            raise RuntimeError('Only an app built with the pinned GUI library is handed on')
        receipt['dependencies']['gui'] = {'selected': False}
        (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')
    # The run stores this folder, so what only the build needed goes.
    for name in ('objects', 'source', 'engine', 'engine-source'):
        shutil.rmtree(output / name)
    for path in output.glob('*.tar'):
        path.unlink()
    return receipt


def check(root: Path, output: Path, sdk: Path, engine_source: Path) -> dict:
    """Refuse a handed-on app that its receipt does not describe, or whose inputs changed."""
    receipt = json.loads((output / 'receipt.json').read_text())
    app = output / 'edi_app'
    if hashlib.sha256(app.read_bytes()).hexdigest() != receipt['binary']:
        raise RuntimeError('The receipt must describe the app kept beside it')
    validate_current_inputs(receipt, root, sdk, engine_source)
    validate_dependencies(receipt, 'selector', root)
    return receipt


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ('--output', '--sdk', '--engine-source'):
        parser.add_argument(name, type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--native', type=Path, help='the app build to link from')
    mode.add_argument('--check', action='store_true', help='check an app linked before')
    parser.add_argument('--handed-on', action='store_true', help='for a job without an app build')
    args = parser.parse_args()
    inputs = (args.output, args.sdk, args.engine_source)
    if args.check:
        print(check(ROOT, *inputs)['binary'])
    else:
        print(link(ROOT, args.native, *inputs, handed_on=args.handed_on)['executable'])
