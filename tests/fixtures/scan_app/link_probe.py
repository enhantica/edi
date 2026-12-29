"""The scan observation host, linked to the app the run has already built.

    python -m tests.fixtures.scan_app.link_probe --native build/app --output FOLDER \\
        --sdk build/crysta-prefix --engine-source build/crysta-src

build_probe.py compiles a whole second app. Here only what the observers change is compiled again:
the app module's own sources, with the library's bounds checks, the two observed core sources, the
observers and the command line. The compiled QML and every other object come from the app build.
"""

import argparse
import contextlib
import filecmp
import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from tests.fixtures.scan_app.build_probe import (
    fingerprint_headers,
    fixture_fingerprint,
    observed_object,
    sdk_inputs,
    snapshot,
    validate_current_inputs,
)

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = Path(__file__).resolve().parent
RECEIPT = ROOT / 'build/tutorial-transactions/scan-app/receipt.json'
MODULE = 'app/CMakeFiles/edi_app_module.dir/'
RUNNER = 'app/CMakeFiles/edi_app_tests.dir/'
CORE = 'core/CMakeFiles/edi_core.dir/src/'
CLI = 'cli/CMakeFiles/easydiffraction.dir/'
MODULE_LIBRARY = 'app/libedi_app_module.a'
CORE_LIBRARY = 'core/libedi_core.a'
CHECKED = [
    '-D_GLIBCXX_ASSERTIONS=1',
    '-D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_EXTENSIVE',
]


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def same_files(one: Path, other: Path) -> bool:
    """Whether two folders hold the same files with the same bytes, their links followed.

    A build names its engine by a folder of links of its own, so two paths can hold one engine.
    """
    ours, theirs = (
        {
            (at / name).relative_to(folder): at / name
            for at, _, names in folder.walk(follow_symlinks=True)
            for name in names
        }
        for folder in (one, other)
    )
    return ours.keys() == theirs.keys() and all(
        path.samefile(theirs[name]) or filecmp.cmp(path, theirs[name], shallow=False)
        for name, path in ours.items()
    )


@contextlib.contextmanager
def whole_or_absent(output: Path):
    """An empty folder for a link to fill, removed again when the link does not finish.

    The run packs what lies beside it, so a half-made folder would stop the app's own artifact.
    """
    shutil.rmtree(output, ignore_errors=True)
    output.mkdir(parents=True)
    try:
        yield
    except BaseException:
        shutil.rmtree(output, ignore_errors=True)
        raise


class AppBuild:
    """The compile and link commands of a finished app build, turned to the observed sources."""

    def __init__(self, native: Path, source: Path, output: Path):
        self.native, self.source, self.output = native, source, output
        cache = (native / 'CMakeCache.txt').read_text(encoding='utf-8')
        self.home = re.search(r'^CMAKE_HOME_DIRECTORY:[^=]*=(.+)$', cache, re.MULTILINE)[1]
        self.sdk = Path(re.search(r'^crysta_DIR:[^=]*=(.+)$', cache, re.MULTILINE)[1]).parents[2]
        # The engine's library as the build's own link commands name it.
        self.engine_library = self.sdk / 'lib/libcrysta_core.a'
        # CMake always writes this entry, and leaves it empty for the pinned GUI library.
        gui = r'^FETCHCONTENT_SOURCE_DIR_GUI_COMPONENTS:[^=]*=(.+)$'
        self.selected_gui = re.search(gui, cache, re.MULTILINE) is not None
        self.commands = {}
        for entry in json.loads((native / 'compile_commands.json').read_text(encoding='utf-8')):
            made = os.path.relpath(entry['output'], entry['directory'])
            self.commands[made] = shlex.split(entry['command'])

    def compile(self, made: str, extra: list[str] | None = None, file: Path | None = None) -> Path:
        """Compile what the build made this object from, or another file with the same options."""
        command = [
            re.sub(rf'{re.escape(self.home)}/(app|core|cli)(?=/|$)', rf'{self.source}/\1', arg)
            for arg in self.commands[made]
        ]
        target = self.output / 'objects' / (file.name + '.o' if file else made)
        target.parent.mkdir(parents=True, exist_ok=True)
        command[command.index('-o') + 1] = str(target)
        if file:
            command[command.index('-c') + 1] = str(file)
        subprocess.run([*command, *(extra or [])], cwd=self.native, check=True)
        return target

    def library(self, made: str, objects: list[Path]) -> Path:
        """A copy of one of the build's libraries with these objects in place of its own."""
        copy = self.output / 'objects' / Path(made).name
        shutil.copyfile(self.native / made, copy)
        own = set(subprocess.check_output(['llvm-ar', 't', str(copy)], text=True).split())
        if missing := {path.name for path in objects} - own:
            raise RuntimeError(f'{made} holds no {sorted(missing)}')
        subprocess.run(['llvm-ar', 'r', str(copy), *map(str, objects)], check=True)
        return copy

    def link(self, target: str, host: Path, libraries: dict[str, Path], objects: list, drop: str):
        """Link as the build links this target, with these objects and libraries for its own."""
        said = subprocess.check_output(
            ['ninja', '-C', str(self.native), '-t', 'commands', target], text=True
        )
        command = shlex.split(said.splitlines()[-1])
        if command[:2] == [':', '&&']:  # the link itself, without the steps after it
            command = command[2 : command.index('&&', 2)]
        command = [
            str(libraries.get(arg, arg))
            for arg in command
            if not arg.startswith('-Wl,--dependency-file=')
            and not (arg.startswith(drop) and 'edi_app_build_commit' not in arg)
        ]
        if absent := {str(path) for path in libraries.values()} - set(command):
            raise RuntimeError(f'{target} does not link {sorted(absent)}')
        at = command.index('-o')
        command[at + 1] = str(host)
        command[at:at] = [str(path) for path in objects]
        subprocess.run(command, cwd=self.native, check=True)


def reference(output: Path, sdk: Path, engine_source: Path) -> Path:
    """The Python binding of the same engine, from its own small build."""
    project, build = output / 'reference-project', output / 'reference-build'
    project.mkdir(parents=True, exist_ok=True)
    (project / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.28)\n'
        'project(scan_reference LANGUAGES CXX)\n'
        'set(CMAKE_CXX_STANDARD 20)\n'
        f'add_subdirectory("{FIXTURE / "reference"}" reference)\n',
        encoding='utf-8',
    )
    command = ['cmake', '-S', str(project), '-B', str(build), '-G', 'Ninja']
    command += ['-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_COMPILER_LAUNCHER=ccache']
    command += [f'-DCMAKE_PREFIX_PATH={sdk};{os.environ["CONDA_PREFIX"]}']
    command += [f'-Dcrysta_DIR={sdk / "lib/cmake/crysta"}']
    command += [f'-DSCAN_CONTRACT_ENGINE_SOURCE={engine_source}']
    subprocess.run(command, check=True)
    library = (build / 'scan-reference-sdk.txt').read_text(encoding='utf-8').splitlines()[0]
    if Path(library).resolve() != (sdk / 'lib/libcrysta_core.a').resolve():
        raise RuntimeError('The Python reference must link the engine of the app build')
    subprocess.run(['cmake', '--build', str(build), '-j', workers()], check=True)
    package = output / 'reference/package'
    shutil.copytree(build / 'reference/package', package, dirs_exist_ok=True)
    return package


def workers() -> str:
    return os.environ.get('CMAKE_BUILD_PARALLEL_LEVEL') or str(min(4, os.cpu_count() or 1))


def module_sources(app: AppBuild) -> list[str]:
    """The objects of the app module's own sources, and of their moc file."""
    moc = 'edi_app_module_autogen/mocs_compilation.cpp.o'
    return [name for name in app.commands if name.startswith((MODULE + 'src/', MODULE + moc))]


def link_host(app: AppBuild, observed: list[Path], faults: Path) -> tuple[Path, Path]:
    """Compile the observed sources and link the host and the command line."""
    fixture = app.source / 'tests/fixtures/scan_app'
    session = MODULE + 'src/session.cpp.o'
    with ThreadPoolExecutor(int(workers())) as pool:
        module = [pool.submit(app.compile, name, CHECKED) for name in module_sources(app)]
        core = [pool.submit(app.compile, f'{CORE}{name}.cpp.o') for name in ('adapter', 'fit_job')]
        own = [
            pool.submit(app.compile, session, [*CHECKED, '-O0'], fixture / name)
            for name in ('probe.cpp', 'native_boundary.cpp')
        ]
        cli = [pool.submit(app.compile, name) for name in app.commands if name.startswith(CLI)]
        cli.append(pool.submit(app.compile, session, None, fixture / 'cli_transfer_fault.cpp'))
    module, core, own, cli = ([job.result() for job in jobs] for jobs in (module, core, own, cli))
    compiler = next(arg for arg in app.commands[session] if not arg.endswith('ccache'))
    command = [compiler, '-std=c++20', '-O2', '-fPIC', str(FIXTURE / 'io_faults.cpp')]
    if sys.platform == 'darwin':
        command += ['-dynamiclib', f'-Wl,-install_name,@loader_path/{faults.name}']
    else:
        command += ['-shared', '-ldl']
    subprocess.run([*command, '-o', str(faults)], check=True)
    host, command_line = app.output / 'scan_app_probe', app.output / 'easydiffraction'
    changed = {MODULE_LIBRARY: app.library(MODULE_LIBRARY, module)}
    changed[CORE_LIBRARY] = app.library(CORE_LIBRARY, core)
    app.link('edi_app_tests', host, changed, [*own, *observed, faults], RUNNER)
    del changed[MODULE_LIBRARY]
    app.link('easydiffraction', command_line, changed, cli, CLI)
    return host, command_line


def link(root: Path, native: Path, output: Path, sdk: Path, engine_source: Path) -> dict:
    """Link the host to the app build and write the receipt the scan tests read."""
    paths = [path.resolve() for path in (root, native, output, sdk, engine_source)]
    with whole_or_absent(paths[2]):
        return link_into(*paths)


def link_into(root: Path, native: Path, output: Path, sdk: Path, engine_source: Path) -> dict:
    compiled_sdk = sdk_inputs(sdk, engine_source)
    source, production = snapshot(root, output, FIXTURE)
    app = AppBuild(native, source, output)
    if not same_files(app.sdk, sdk):
        raise RuntimeError('The scan host must use the engine the app was built with')
    suffix = '.dylib' if sys.platform == 'darwin' else '.so'
    faults = output / f'libscan_io_faults{suffix}'
    host, command_line = link_host(app, list(observed_object(sdk, output, FIXTURE)), faults)
    package = reference(output, sdk, engine_source)
    receipt = {
        'production': production,
        'compiled_inputs': {'production': production, 'sdk': compiled_sdk},
        'fixture': fixture_fingerprint(FIXTURE),
        'sdk_headers': fingerprint_headers(sdk / 'include'),
        'engine_sha': compiled_sdk['identity'],
        'sdk_library': digest(sdk / 'lib/libcrysta_core.a'),
        'engine_source': str(engine_source),
        'executable': str(host),
        'binary': digest(host),
        'cli': {'path': str(command_line), 'sha256': digest(command_line)},
        'io_fault_library': {'path': str(faults), 'sha256': digest(faults)},
        'reference_package': str(package),
        'reference_binary': {
            path.name: digest(path) for path in sorted(package.glob('crysta/_crysta.*'))
        },
    }
    validate_current_inputs(receipt, root, sdk, engine_source)
    # The run stores this folder, so what only the build needed goes.
    for name in ('objects', 'source', 'reference-project', 'reference-build'):
        shutil.rmtree(output / name)
    for path in (output / 'source.tar', *output.glob('*.o')):
        path.unlink()
    # crysta's Python files are not stored: whoever uses the binding has them in the source.
    for path in (package / 'crysta').glob('*.py'):
        path.unlink()
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    return receipt


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ('--native', '--output', '--sdk', '--engine-source'):
        parser.add_argument(name, type=Path, required=True)
    args = parser.parse_args()
    print(link(ROOT, args.native, args.output, args.sdk, args.engine_source)['executable'])
