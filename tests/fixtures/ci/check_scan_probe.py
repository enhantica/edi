# SPDX-License-Identifier: BSD-3-Clause
"""The scan tests' observer goes from one job to the system parts without crysta's source."""

import hashlib
import json
import os
import sys
import tarfile
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/ci'))

import scan_probe  # noqa: E402

SHA = 'a' * 40


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write(path, text, mode=0o644):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding='utf-8')
    path.chmod(mode)
    return path


@pytest.fixture
def built(tmp_path):
    """A small SDK, crysta source and built observer, with the receipt build_probe.py writes."""
    sdk, source, probe = tmp_path / 'sdk', tmp_path / 'source', tmp_path / 'probe'
    write(sdk / 'share/crysta-sdk/manifest.json', json.dumps({'source_sha': SHA}))
    write(sdk / '.crysta-sha', SHA)
    write(sdk / 'include/crysta/fit.hpp', 'int fit();\n')
    write(sdk / 'lib/libcrysta_core.a', 'archive')
    write(source / 'CRYSTA_SOURCE_SHA', SHA)
    write(source / 'src/secret_solver.cpp', 'int solver;\n')
    write(source / 'src/bindings/bind_fit.cpp', 'int binding;\n')
    write(source / 'lib/crysta/__init__.py', 'a line of the library\n')
    write(source / 'CMakeLists.txt', 'project(crysta)\n')
    write(source / 'pyproject.toml', '[project]\n')
    observer = write(probe / 'cmake/tests/scan_app_probe', 'observer', 0o755)
    cli = write(probe / 'cmake/cli/easydiffraction', 'cli', 0o755)
    faults = write(probe / 'cmake/tests/libscan_io_faults.so', 'faults', 0o755)
    package = probe / 'cmake/tests/reference/package'
    binding = write(package / 'crysta/_crysta.abi3.so', 'binding', 0o755)
    write(package / 'crysta/__init__.py', 'a line of the library\n')
    lists = scan_probe.crysta_lists(sdk, source)
    receipt = {
        'compiled_inputs': {'production': {'app/main.cpp': '1'}, 'sdk': lists['sdk']},
        'sdk_headers': lists['sdk_headers'],
        'reference_source': lists['reference_source'],
        'executable': str(observer),
        'binary': sha(observer),
        'cli': {'path': str(cli), 'sha256': sha(cli)},
        'io_fault_library': {'path': str(faults), 'sha256': sha(faults)},
        'reference_package': str(package),
        'reference_binary': {binding.name: sha(binding)},
        'engine_sha': SHA,
    }
    write(probe / 'receipt.json', json.dumps(receipt))
    scan_probe.pack(probe, tmp_path / 'kept')
    return tmp_path, receipt


def test_nothing_kept_names_or_holds_the_source(built):
    folder, _ = built
    text = (folder / 'kept/receipt.json').read_text(encoding='utf-8')
    with tarfile.open(folder / 'kept/programs.tar') as archive:
        names = archive.getnames()
    for name in ('secret_solver', 'bind_fit', 'fit.hpp'):
        assert name not in text
    assert sorted(Path(name).name for name in names) == [
        '_crysta.abi3.so',
        'easydiffraction',
        'libscan_io_faults.so',
        'scan_app_probe',
    ]


def test_a_part_gets_the_receipt_and_programs_as_they_were_built(built):
    folder, receipt = built
    (folder / 'probe').rename(folder / 'gone')
    scan_probe.restore(folder / 'probe', folder / 'kept', folder / 'sdk', folder / 'source')
    assert json.loads((folder / 'probe/receipt.json').read_text(encoding='utf-8')) == receipt
    assert sha(Path(receipt['executable'])) == receipt['binary']
    assert os.access(receipt['executable'], os.X_OK)
    module = Path(receipt['reference_package']) / 'crysta/__init__.py'
    assert module.read_text(encoding='utf-8') == 'a line of the library\n'


@pytest.mark.parametrize(
    'changed',
    ['source/src/secret_solver.cpp', 'sdk/include/crysta/fit.hpp', 'sdk/lib/libcrysta_core.a'],
)
def test_another_crysta_is_refused(built, changed):
    folder, _ = built
    write(folder / changed, 'something else\n')
    (folder / 'probe').rename(folder / 'gone')
    with pytest.raises(SystemExit, match='not the one the observer was built with'):
        scan_probe.restore(folder / 'probe', folder / 'kept', folder / 'sdk', folder / 'source')
    assert not (folder / 'probe').exists()
