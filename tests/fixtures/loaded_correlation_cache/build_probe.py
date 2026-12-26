"""Build the actual loaded-correlation view with a counting observer around its numeric reads."""

import argparse
import hashlib
import json
import os
import shutil
import subprocess
from pathlib import Path


def build_runtime_path(build):
    """Read the complete activated runtime search path that built the probe."""
    record = json.loads((Path(build) / 'runtime-path.json').read_text(encoding='utf-8'))
    if (
        not isinstance(record, dict)
        or record.keys() != {'schema', 'path'}
        or record['schema'] != 1
        or not isinstance(record['path'], str)
        or not record['path'].strip()
    ):
        raise RuntimeError('The cache probe requires its recorded build runtime PATH')
    return record['path']


def probe_environment(build):
    """Keep Windows launches on the actual Qt DLL directory selected by CMake."""
    environment = os.environ.copy()
    if os.name == 'nt':
        directory = (Path(build) / 'cmake/qt-runtime-dir.txt').read_text(encoding='utf-8').strip()
        if not directory or not Path(directory).is_absolute() or not Path(directory).is_dir():
            raise RuntimeError('The cache probe requires its configured Qt runtime directory')
        inherited = environment.get('PATH', '')
        environment['PATH'] = os.pathsep.join([
            directory,
            build_runtime_path(build),
            *([inherited] if inherited else []),
        ])
    return environment


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--core', type=Path, required=True)
    args = parser.parse_args()
    source = args.build / 'source'
    fixture = source / 'tests/fixtures/loaded_correlation_cache'
    view = source / 'app/src'
    view.mkdir(parents=True, exist_ok=True)
    shutil.copytree(Path(__file__).parent, fixture, dirs_exist_ok=True)
    shutil.copy2(Path(__file__).parent.parent / 'native_core.cmake', fixture.parent)
    inputs = {}
    for name in [
        'correlation_view_model.cpp',
        'correlation_view_model.hpp',
        'neutral_formats.hpp',
    ]:
        original = args.root / 'app/src' / name
        shutil.copy2(original, view / name)
        inputs[str(original)] = hashlib.sha256(original.read_bytes()).hexdigest()
    copied = view / 'correlation_view_model.cpp'
    original = copied.read_text()
    marker = 'kept.values.push_back(row->correlation.get());'
    if original.count(marker) != 1:
        message = 'The numeric-read observer must reach the one real row-to-cache copy'
        raise RuntimeError(message)
    copied.write_text(
        original.replace(marker, 'kept.values.push_back(observed_correlation_value(*row));')
    )
    inputs['numeric_read_observer'] = hashlib.sha256(copied.read_bytes()).hexdigest()
    inputs[str(args.core)] = hashlib.sha256(args.core.read_bytes()).hexdigest()
    (args.build / 'inputs.json').write_text(json.dumps(inputs, indent=2) + '\n')
    subprocess.run(
        [
            'cmake',
            '-S',
            str(fixture),
            '-B',
            str(args.build / 'cmake'),
            '-G',
            'Ninja',
            '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_PREFIX_PATH=' + str(args.sdk) + ';' + os.environ['CONDA_PREFIX'],
            '-Dcrysta_DIR=' + str(args.sdk / 'lib/cmake/crysta'),
            '-DEDI_INCLUDE=' + str(args.root / 'core/include'),
            '-DEDI_VIEW=' + str(view),
            '-DEDI_CORE=' + str(args.core),
        ],
        check=True,
    )
    subprocess.run(
        ['cmake', '--build', str(args.build / 'cmake'), '--target', 'cache_probe', '-j', '2'],
        check=True,
    )
    (args.build / 'runtime-path.json').write_text(
        json.dumps({'schema': 1, 'path': os.environ['PATH']}) + '\n', encoding='utf-8'
    )
    if os.name == 'nt':
        inspector = shutil.which('dumpbin')
        if not inspector:
            raise RuntimeError('The Windows compiler must provide the probe import inspector')
        imports = subprocess.run(
            [inspector, '/nologo', '/dependents', str(args.build / 'cmake/cache_probe.exe')],
            check=True,
            capture_output=True,
            text=True,
        ).stdout
        (args.build / 'imports.txt').write_text(imports, encoding='utf-8')
        print('CACHE_PROBE_IMPORTS\n' + imports, flush=True)


if __name__ == '__main__':
    main()
