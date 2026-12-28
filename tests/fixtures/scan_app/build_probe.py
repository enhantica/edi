"""Build the observation host without touching the product build or app tier switches."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import tarfile
from pathlib import Path


def fingerprint(root):
    paths = sorted({
        *root.glob('app/src/**/*'),
        *root.glob('app/qml/**/*'),
        *root.glob('cli/**/*'),
        *root.glob('core/src/**/*'),
        *root.glob('core/include/edi/**/*'),
        *root.glob('cmake/**/*'),
        root / 'app/main.cpp',
        root / 'CMakeLists.txt',
        root / 'app/CMakeLists.txt',
        root / 'core/CMakeLists.txt',
        root / 'pixi.toml',
        root / 'pixi.lock',
        *root.glob('data/**/*'),
        *root.glob('app/resources/**/*'),
        *root.glob('docs/user/cli/*/project/**/*'),
    })
    return {
        path.relative_to(root).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in paths
        if path.is_file()
    }


def fixture_fingerprint(root):
    local = {
        path.relative_to(root).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in sorted(root.rglob('*'))
        if path.is_file() and path.suffix in {'.cpp', '.hpp', '.py', '.txt'}
    }
    shared = '../project_output/fault_interpose.h'
    local[shared] = hashlib.sha256((root / shared).read_bytes()).hexdigest()
    return local


def fingerprint_headers(root):
    return {
        path.relative_to(root).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in sorted(root.rglob('*.hpp'))
    }


def listing_digest(files):
    """One digest for a listing of files: a receipt a run stores must not name crysta's sources."""
    return hashlib.sha256(json.dumps(files, sort_keys=True).encode()).hexdigest()


def engine_files(engine_source):
    """The engine's source files, each with its digest."""
    engine_source = Path(engine_source).resolve()
    files = {
        path.relative_to(engine_source).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
        for part in ('src', 'include', 'data', 'cmake', 'lib')
        for path in sorted((engine_source / part).rglob('*'))
        if path.is_file()
    }
    for name in ('CMakeLists.txt', 'pyproject.toml'):
        files[name] = hashlib.sha256((engine_source / name).read_bytes()).hexdigest()
    if not any(name.startswith('src/') for name in files):
        raise RuntimeError('App receipts require actual source inputs for the selected SDK')
    return files


def sdk_inputs(sdk, engine_source):
    sdk, engine_source = Path(sdk).resolve(), Path(engine_source).resolve()
    manifest = json.loads((sdk / 'share/crysta-sdk/manifest.json').read_text())
    identity = (sdk / '.crysta-sha').read_text().strip()
    if identity != manifest['source_sha']:
        raise RuntimeError('App receipts require the selected SDK manifest and linked identity')
    if (engine_source / '.git').exists():
        source_sha = subprocess.check_output(
            ['git', '-C', str(engine_source), 'rev-parse', 'HEAD'], text=True
        ).strip()
    else:
        source_sha = (engine_source / 'CRYSTA_SOURCE_SHA').read_text().strip()
    if source_sha != identity:
        raise RuntimeError('App receipts require the SDK source identity in the selected tree')
    return {
        'identity': identity,
        'manifest': manifest,
        'headers': fingerprint_headers(sdk / 'include'),
        'library': hashlib.sha256((sdk / 'lib/libcrysta_core.a').read_bytes()).hexdigest(),
        'sources': listing_digest(engine_files(engine_source)),
    }


def validate_current_inputs(receipt, root, sdk, engine_source):
    actual = {'production': fingerprint(root), 'sdk': sdk_inputs(sdk, engine_source)}
    expected = receipt.get('compiled_inputs', {})
    for name, inputs in actual.items():
        if expected.get(name) != inputs:
            raise RuntimeError(
                f'App receipts refuse stale current production or selected SDK inputs ({name})'
            )
    if receipt['engine_sha'] != actual['sdk']['identity']:
        raise RuntimeError('App receipts require the currently selected engine identity')


def validate_fixture(receipt, fixture):
    actual = {
        p.name: hashlib.sha256(p.read_bytes()).hexdigest()
        for p in fixture.iterdir()
        if p.is_file()
    }
    if actual != receipt['fixture']:
        raise RuntimeError('App receipt refuses changed compiled observer or build inputs')


def run(command, **kwargs):
    subprocess.run(command, check=True, **kwargs)


def snapshot(root, build, fixture):
    source = build / 'source'
    source.mkdir(parents=True, exist_ok=True)
    (source / 'app/src/scan_contract_sink.hpp').unlink(missing_ok=True)
    (source / 'app/src/scan_contract_iterate_sink.hpp').unlink(missing_ok=True)
    (source / 'core/src/scan_contract_fit_sink.hpp').unlink(missing_ok=True)
    (source / 'core/src/scan_contract_iterate_sink.hpp').unlink(missing_ok=True)
    archive = build / 'source.tar'
    with archive.open('wb') as stream:
        run(['git', '-C', str(root), 'archive', 'HEAD'], stdout=stream)
    with tarfile.open(archive) as stream:
        stream.extractall(source, filter='data')
    shutil.copytree(fixture, source / 'tests/fixtures/scan_app', dirs_exist_ok=True)
    hashes = fingerprint(source)
    if hashes != fingerprint(root):
        raise RuntimeError(
            'App probe production files must match HEAD before building the snapshot'
        )
    install_fit_input_observer(source, fixture)
    cmake = source / 'CMakeLists.txt'
    cmake.write_text(cmake.read_text() + '\nadd_subdirectory(tests/fixtures/scan_app)\n')
    core_cmake = source / 'core/CMakeLists.txt'
    core_cmake.write_text(
        core_cmake.read_text() + '\nfile(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/scan-core-sdk.txt" '
        'CONTENT "$<TARGET_FILE:crysta::crysta>\\n'
        '$<TARGET_PROPERTY:crysta::crysta,INTERFACE_INCLUDE_DIRECTORIES>")\n'
    )
    layer = source / 'app/src/measured_layer.cpp'
    marker = '    points_ = points;'
    text = layer.read_text()
    if text.count(marker) != 1:
        raise RuntimeError('Evolution observer must reach MeasuredLayer.setData')
    text = text.replace(
        marker, '    scan_contract_layer_receipt(points, low, high);\n' + marker, 1
    )
    text = '#include "scan_contract_sink.hpp"\n' + text
    layer.write_text(text)
    shutil.copyfile(fixture / 'scan_contract_sink.hpp', source / 'app/src/scan_contract_sink.hpp')
    install_iterate_observer(source, fixture)
    install_save_observer(source)
    install_browser_observer(source)
    install_transfer_observer(source)
    return source, hashes


def install_fit_input_observer(source, fixture):
    adapter = source / 'core/src/adapter.cpp'
    text = adapter.read_text()
    marker = 'const PreambleCallback& on_start, const CancelCallback& should_cancel) {'
    if text.count(marker) != 1:
        raise RuntimeError(
            'Single fit identity actor must reach the effective measured-data entry'
        )
    text = text.replace(marker, marker + '\n    scan_contract_fit_data(grid, observed, sigma);', 1)
    adapter.write_text('#include "scan_contract_fit_sink.hpp"\n' + text)
    shutil.copyfile(
        fixture / 'scan_contract_fit_sink.hpp', source / 'core/src/scan_contract_fit_sink.hpp'
    )


def install_transfer_observer(source):
    adapter = source / 'core/src/adapter.cpp'
    opening = '        // Translate the terminal result exactly as fit does:'
    allocation = 'const std::vector<detail::RefinedValue> refined = refined_scan_values('
    text = adapter.read_text()
    if text.count(opening) != 1 or allocation not in text.split(opening, 1)[1]:
        raise RuntimeError('The transfer observer needs the terminal scan allocation')
    prefix, transfer = text.split(opening, 1)
    adapter.write_text(
        'extern void scan_contract_before_scan_transfer();\n'
        + prefix
        + opening
        + transfer.replace(
            allocation, 'scan_contract_before_scan_transfer();\n        ' + allocation, 1
        )
    )


def install_browser_observer(source):
    header = source / 'app/src/session.hpp'
    text = header.read_text()
    marker = 'class Session : public QObject {'
    if text.count(marker) != 1:
        raise RuntimeError('The browser witness needs the native Session save handoff')
    header.write_text(
        '#include <QJsonObject>\n'
        + text.replace(
            marker, marker + '\n    friend QJsonObject scan_contract_browser_save(Session&);'
        )
    )


def install_save_observer(source):
    session = source / 'app/src/session.cpp'
    text = session.read_text()
    marker = '        edi::save_project_as(*copy, staged.folder.toStdString(), migratedResults);'
    if text.count(marker) != 1:
        raise RuntimeError('The save observer needs the real staged copy boundary')
    session.write_text(
        'extern void scan_contract_stage_copy();\n'
        + text.replace(marker, '        scan_contract_stage_copy();\n' + marker, 1)
    )


def install_iterate_observer(source, fixture):
    vm = source / 'app/src/fit_view_model.cpp'
    marker = 'owner_.showParametricIterate(iterate);'
    text = vm.read_text()
    if text.count(marker) != 1:
        raise RuntimeError('The live slice observer must reach the real Joint iterate callback')
    text = text.replace(marker, marker + ' scan_contract_iterate(owner_, iterate);', 1)
    vm.write_text('#include "scan_contract_iterate_sink.hpp"\n' + text)
    shutil.copyfile(
        fixture / 'scan_contract_iterate_sink.hpp',
        source / 'app/src/scan_contract_iterate_sink.hpp',
    )
    job = source / 'core/src/fit_job.cpp'
    text = job.read_text()
    compute = 'const auto now = std::chrono::steady_clock::now();'
    marker = 'on_iterate = [&held_iterate, &sent_at, &send_iterate]'
    if text.count(marker) != 1 or compute not in text.split(marker, 1)[1]:
        raise RuntimeError('The Joint worker must expose fixture pacing before delivery')
    prefix, current = text.split(marker, 1)
    current = current.replace(
        compute,
        'scan_contract_admit_joint_frame(iterate.iteration);\n                    ' + compute,
        1,
    )
    text = prefix + marker + current
    marker = 'if (self->open && self->hooks.parametric_iterate)'
    if text.count(marker) != 1:
        raise RuntimeError('The Joint worker must expose fixture pacing after delivery')
    before, after = text.split(marker, 1)
    dispatch = 'emit([self, iterate = std::move(iterate)] {'
    end = '                });'
    if dispatch not in before or end not in after:
        raise RuntimeError('The live frame worker uses the real queued delivery')
    at = before.rindex(dispatch)
    before = (
        before[:at] + 'const int iteration = iterate.iteration;\n                ' + before[at:]
    )
    after = after.replace(
        end, end + '\n                scan_contract_hold_joint_frame(iteration);', 1
    )
    job.write_text('#include "scan_contract_iterate_sink.hpp"\n' + before + marker + after)
    shutil.copyfile(
        fixture / 'scan_contract_iterate_sink.hpp',
        source / 'core/src/scan_contract_iterate_sink.hpp',
    )


def observe_entry(library, build, symbol, replacement, destination, objcopy):
    members = subprocess.check_output(['llvm-ar', 't', str(library)], text=True).splitlines()
    definitions = subprocess.check_output(
        ['llvm-nm', '-A', '--defined-only', str(library)], text=True
    ).splitlines()
    found = [line for line in definitions if line.split()[-1:] == [symbol]]
    if len(found) != 1:
        raise RuntimeError('Native actor must reach one compiled public entry definition')
    member = [
        name
        for name in members
        if any(
            token in found[0] for token in (':' + name + ':', '(' + name + '):', '[' + name + ']:')
        )
    ]
    if len(member) != 1:
        raise RuntimeError('Native actor must bind its actual archive member')
    fit_object = build / destination
    with fit_object.open('wb') as output:
        run(['llvm-ar', 'p', str(library), member[0]], stdout=output)
    run([objcopy, '--redefine-sym=' + symbol + '=' + replacement, str(fit_object)])
    return fit_object


def observed_object(sdk, build, fixture):
    # Rename only the public driver definition and optimizer reference in the SDK object.
    # Its instruction bytes and all reads/CSV writes remain the installed implementation.
    library = sdk / 'lib/libcrysta_core.a'
    member = [
        name
        for name in subprocess.check_output(['llvm-ar', 't', str(library)], text=True).splitlines()
        if name == 'sequential.cpp.o'
    ]
    if len(member) != 1:
        raise RuntimeError('Scan execution: installed SDK must have one compiled scan object')
    native_object = build / 'observed_scan.o'
    with native_object.open('wb') as output:
        run(['llvm-ar', 'p', str(library), member[0]], stdout=output)
    names = [
        line.split()[-1]
        for line in subprocess.check_output(
            ['llvm-nm', '-g', str(native_object)], text=True
        ).splitlines()
        if line.split()
    ]
    # Mach-O's extra underscore is removed below; Darwin LLVM must not strip again.
    demangled = subprocess.check_output(
        ['llvm-cxxfilt', '--no-strip-underscore'],
        input='\n'.join(name[1:] if name.startswith('__Z') else name for name in names) + '\n',
        text=True,
    ).splitlines()
    optimizer = [
        name
        for name, readable in zip(names, demangled, strict=True)
        if readable.partition('(')[0] == 'crysta::fit_scan_file'
    ]
    # Obtain this toolchain's exact wrapper symbol spellings from its own object.
    wrapper_object = build / 'boundary.o'
    run([
        os.environ.get('CXX', 'c++'),
        '-std=c++20',
        '-I' + str(sdk / 'include'),
        '-I' + str(Path(os.environ['CONDA_PREFIX']) / 'include/eigen3'),
        '-I' + str(fixture),
        '-c',
        str(fixture / 'native_boundary.cpp'),
        '-o',
        str(wrapper_object),
    ])
    wrappers = subprocess.check_output(
        ['llvm-nm', '-g', str(wrapper_object)], text=True
    ).splitlines()
    wrapper_names = [line.split()[-1] for line in wrappers if line.split()]
    driver = [
        name
        for name, readable in zip(names, demangled, strict=True)
        if readable.partition('(')[0] == 'crysta::sequential_fit_project' and name in wrapper_names
    ]
    if len(optimizer) != 1 or len(driver) != 1:
        raise RuntimeError('Scan execution: compiled native boundaries must resolve uniquely')
    if optimizer[0] not in wrapper_names:
        raise RuntimeError(
            'Scan optimizer observer must match the actual compiled callback signature'
        )
    real = next(name for name in wrapper_names if 'scan_contract_real_sequential' in name)
    reader = [name for name in wrapper_names if 'read_sequential_scan_data' in name]
    if len(reader) != 1:
        raise RuntimeError('Pending-selection actor must reach the compiled public dataset reader')
    entry = next(name for name in wrapper_names if 'scan_contract_optimizer' in name)
    objcopy = shutil.which('llvm-objcopy')
    if not objcopy:
        raise RuntimeError('Scan execution: declared LLVM object-copy tool is required')
    run([
        objcopy,
        '--redefine-sym=' + driver[0] + '=' + real,
        '--redefine-sym=' + optimizer[0] + '=' + entry,
        str(native_object),
    ])
    fit_object = observe_entry(
        library,
        build,
        optimizer[0],
        next(name for name in wrapper_names if 'scan_contract_real_fit' in name),
        'observed_fit.o',
        objcopy,
    )
    if not any(
        ' U ' in line and line.split()[-1] == driver[0]
        for line in subprocess.check_output(
            ['llvm-nm', '-g', str(fit_object)], text=True
        ).splitlines()
    ):
        raise RuntimeError('Scan completion observer must reach the actual compiled fit dispatch')
    return (
        native_object,
        fit_object,
        observe_entry(
            library,
            build,
            reader[0],
            next(name for name in wrapper_names if 'scan_contract_real_dataset_read' in name),
            'observed_reader.o',
            objcopy,
        ),
    )


def cli_receipt(build):
    executable = Path((build / 'cmake/scan-cli-path.txt').read_text().strip())
    return {'path': str(executable), 'sha256': hashlib.sha256(executable.read_bytes()).hexdigest()}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--engine-source', type=Path)
    parser.add_argument('--gui-source', type=Path)
    parser.add_argument('--python', type=Path)
    args = parser.parse_args()
    root = args.root.resolve()
    build = args.build.resolve()
    fixture = Path(__file__).resolve().parent
    compiled_sdk = sdk_inputs(args.sdk, args.engine_source)
    source, hashes = snapshot(root, build, fixture)
    objects = observed_object(args.sdk, build, fixture)
    command = [
        'cmake',
        '-S',
        str(source),
        '-B',
        str(build / 'cmake'),
        '-G',
        'Ninja',
        '-DEDI_BUILD_APP=ON',
        '-DEDI_BUILD_BINDINGS=OFF',
        *[
            '-DSCAN_CONTRACT_NATIVE_' + name + '=' + str(path)
            for name, path in zip(('OBJECT', 'FIT_OBJECT', 'READ_OBJECT'), objects, strict=True)
        ],
        '-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_CXX_COMPILER_LAUNCHER=ccache',
        '-DCMAKE_PREFIX_PATH=' + str(args.sdk) + ';' + os.environ['CONDA_PREFIX'],
        '-Dcrysta_DIR=' + str(args.sdk / 'lib/cmake/crysta'),
    ]
    if args.python:
        command.extend([
            '-DPython_EXECUTABLE=' + str(args.python),
            '-Dnanobind_DIR='
            + subprocess.check_output(
                [str(args.python), '-m', 'nanobind', '--cmake_dir'], text=True
            ).strip(),
        ])
    if os.environ.get('CXX'):
        command.append('-DCMAKE_CXX_COMPILER=' + os.environ['CXX'])
    command.append('-DSCAN_CONTRACT_ENGINE_SOURCE=' + str(args.engine_source))
    if args.gui_source:
        command.append('-DFETCHCONTENT_SOURCE_DIR_GUI_COMPONENTS=' + str(args.gui_source))
    run(command)
    for record in ('scan-core-sdk.txt', 'scan-reference-sdk.txt'):
        lines = (build / 'cmake' / record).read_text().splitlines()
        # Published SDK prefixes expose their headers through a symlink.
        includes = [Path(path).resolve() for path in lines[1].split(';')]
        if (
            Path(lines[0]).resolve() != (args.sdk / 'lib/libcrysta_core.a').resolve()
            or (args.sdk / 'include').resolve() not in includes
        ):
            raise RuntimeError('Scan execution: effective CMake SDK library/header paths differ')
    jobs = (
        os.environ.get('CMAKE_BUILD_PARALLEL_LEVEL')
        or subprocess.check_output(
            ['bash', str(args.engine_source / 'tools/ci/test-workers.sh')], text=True
        ).strip()
    )
    run([
        'cmake',
        '--build',
        str(build / 'cmake'),
        '--target',
        'scan_app_probe',
        'scan_reference',
        'easydiffraction',
        '-j',
        jobs,
    ])
    receipt = {
        'production': hashes,
        'compiled_inputs': {'production': hashes, 'sdk': compiled_sdk},
        'fixture': fixture_fingerprint(fixture),
        'sdk_headers': fingerprint_headers(args.sdk / 'include'),
        'engine_sha': compiled_sdk['identity'],
        'sdk_library': hashlib.sha256(
            (args.sdk / 'lib/libcrysta_core.a').read_bytes()
        ).hexdigest(),
        'engine_source': str(args.engine_source),
        'executable': str(build / 'cmake/tests/fixtures/scan_app/scan_app_probe'),
    }
    receipt['reference_package'] = str(build / 'cmake/tests/fixtures/scan_app/reference/package')
    receipt['reference_binary'] = {
        path.name: hashlib.sha256(path.read_bytes()).hexdigest()
        for path in sorted(Path(receipt['reference_package']).glob('crysta/_crysta.*'))
        if path.is_file()
    }
    receipt['binary'] = hashlib.sha256(Path(receipt['executable']).read_bytes()).hexdigest()
    receipt['cli'] = cli_receipt(build)
    io_library = Path((build / 'cmake/scan-io-library.txt').read_text())
    receipt['io_fault_library'] = {
        'path': str(io_library),
        'sha256': hashlib.sha256(io_library.read_bytes()).hexdigest(),
    }
    validate_current_inputs(receipt, root, args.sdk, args.engine_source)
    (build / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')


if __name__ == '__main__':
    main()
