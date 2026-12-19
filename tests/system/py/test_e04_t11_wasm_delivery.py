"""Delivery requirements; runtime artifacts belong to the dedicated wasm job.

The native CLI capture is the oracle for wasm numerics. Build-specific browser
runs are separate from this fast delivery gate and the disabled desktop app tier.
"""

from __future__ import annotations

import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tomllib
import zipfile
from pathlib import Path

import pytest
import yaml

from tests.fixtures import experiment_blocks
from tests.fixtures.e04_t11_wasm.cli_domains import domain, historical_bytes, input_bytes
from tests.fixtures.e09_t75_workflow import STORE_ACTION, artifact_options
from tests.fixtures.metadata_transition.source_bytes import read_previous
from tests.fixtures.native_process import environment_bash
from tests.fixtures.web_parallel.numeric import uncertainty_tolerances

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / 'tests/fixtures/e04_t11_wasm'
VENDOR = json.loads((ROOT / 'tests/fixtures/report_transport/vendor.json').read_text())


def _stage_webapp_packer_inputs(root: Path) -> dict[str, bytes]:
    scripts = root / 'tools/ci'
    scripts.mkdir(parents=True)
    for name in ('wasm-pack.sh', 'wasm-env.sh', 'wasm_import_check.mjs', 'web_size.py'):
        shutil.copy2(ROOT / 'tools/ci' / name, scripts / name)
    rules = root / 'cmake/EdiGuiBase.cmake'
    rules.parent.mkdir()
    shutil.copy2(ROOT / 'cmake/EdiGuiBase.cmake', rules)
    shutil.copytree(ROOT / 'app/resources/fonts', root / 'app/resources/fonts')
    shutil.copytree(ROOT / 'app/web', root / 'app/web')
    components = Path('app/qml/Components')
    (root / components).mkdir(parents=True)
    shared_intro = ('HomeSeasons.js', 'DecemberIntro.js')
    for name in shared_intro:
        shutil.copy2(ROOT / components / name, root / components / name)
    intro_assets = {name: (ROOT / components / name).read_bytes() for name in shared_intro}
    intro_assets['DecemberHatSvg.js'] = (ROOT / 'app/web/DecemberHatSvg.js').read_bytes()
    for name in VENDOR:
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / name, root / name)
    for name in ('DEPENDENCIES.md', 'LICENSE', 'COPYING', 'THIRD-PARTY-NOTICES'):
        shutil.copy2(ROOT / name, root / name)
    return intro_assets


def test_public_webapp_packer_excludes_native_build_outputs(tmp_path):
    root = tmp_path / 'source'
    intro_assets = _stage_webapp_packer_inputs(root)
    toolchain = tmp_path / 'toolchain'
    node = toolchain / 'emsdk-4.0.7/node/transport/bin/node'
    node.parent.mkdir(parents=True)
    node.write_text('#!/bin/sh\nexit 0\n', newline='\n')
    node.chmod(0o755)
    # Transport inventory only: the real module/link validator has its own gates.
    native = {'engine.a', 'engine.so', 'engine.dll', 'engine.o', '_edi.pyd'}
    for mode in ('multithread', 'singlethread'):
        app = root / 'build/wasm' / mode / 'app/app'
        app.mkdir(parents=True)
        for name in ('edi_app.js', 'edi_app.wasm', 'qtloader.js', 'CRYSTA_SOURCE_SHA'):
            (app / name).write_bytes(('independent transport ' + mode + name).encode())
        for name in native:
            (app / name).write_bytes(b'private native object transport witness')
    binary = root / 'build/ci/core/engine.a'
    binary.parent.mkdir(parents=True)
    binary.write_bytes(b'private native object transport witness')
    env = {**os.environ, 'EDI_WASM_TOOLCHAIN': str(toolchain)}
    env['PATH'] = str(Path(sys.executable).parent) + os.pathsep + env['PATH']
    run = subprocess.run(
        [environment_bash(), str(root / 'tools/ci/wasm-pack.sh')],
        cwd=root,
        env=env,
        capture_output=True,
        text=True,
        check=False,
        timeout=8,
    )
    assert run.returncode == 0, (
        'the actual webapp packer must complete the independent transport inventory: ' + run.stderr
    )
    with zipfile.ZipFile(root / 'build/wasm/edi-webapp.zip') as archive:
        names = archive.namelist()
        builds = json.loads(archive.read('build.json'))
        assert set(builds) - {'release'} == {'multithread'}, (
            'The packed manifest exposes exactly the sole multithread kit'
        )
        assert not any('singlethread' in name for name in names), (
            'A stale cached serial source tree cannot leak into the delivered site'
        )
        assert not any(Path(name).name in native or name.startswith('build/') for name in names), (
            'public webapp packaging must exclude native libraries, objects and build trees'
        )
        assert {
            name: archive.read(name) for name in names if name.startswith('report/vendor/')
        } == {'report/vendor/' + Path(name).name: (ROOT / name).read_bytes() for name in VENDOR}, (
            'The transport carries exactly the three declared report vendor files byte for byte'
        )
        assert {
            name: archive.read(name) for name in names if name in intro_assets
        } == intro_assets, 'The ZIP serves each seasonal Home script byte for byte at its root'
        assert sum(Path(name).name == 'edi_app.wasm' for name in names) == 1, (
            'excluding native objects retains exactly the sole multithread WebAssembly output'
        )
    docs = root / 'site'
    docs.mkdir()
    (docs / 'index.html').write_text('Independent documentation transport witness')
    site = root / 'build/wasm/site'
    expected = {
        path.relative_to(site): path.read_bytes() for path in site.rglob('*') if path.is_file()
    }
    placed = subprocess.run(
        [environment_bash(), str(ROOT / 'tools/ci/docs-webapp.sh'), str(site), str(docs)],
        env=env,
        capture_output=True,
        text=True,
        check=False,
        timeout=8,
    )
    assert placed.returncode == 0, (
        'the actual publisher must place the packed app: ' + placed.stderr
    )
    assert {
        path.relative_to(docs / 'webapp'): path.read_bytes()
        for path in (docs / 'webapp').rglob('*')
        if path.is_file()
    } == expected, 'public docs placement must preserve every packed webapp asset byte'
    assert (docs / 'index.html').read_text() == 'Independent documentation transport witness', (
        'placing the webapp must preserve the rendered documentation landing page'
    )


def test_public_webapp_packer_preserves_inventory_through_symlinked_build_parent(tmp_path):
    physical = tmp_path / 'physical wasm'
    physical.mkdir()
    alias = tmp_path / 'source/build/wasm'
    alias.parent.mkdir(parents=True)
    alias.symlink_to(physical, target_is_directory=True)
    assert alias.is_symlink(), 'The actual packer follows an armed external build-parent alias'
    # Reuse EVERY original actual-packer/archive/vendor/docs-placement assertion,
    # with the SAME fixture bytes and ordinary subprocess budgets.
    test_public_webapp_packer_excludes_native_build_outputs(tmp_path)
    assert (physical / 'edi-webapp.zip').is_file(), (
        'The normal site zip is published at the actual destination'
    )
    assert (physical / 'site').is_dir(), (
        'The packed site lives under the same physical build parent'
    )


def test_native_fixture_is_bound_to_the_committed_nontrivial_project():
    oracle = json.loads((FIXTURE / 'native.json').read_text())
    digest = hashlib.sha256()
    for name, data in sorted(historical_bytes(input_bytes(ROOT), domain()).items()):
        digest.update(name.encode() + b'\0')
        digest.update(data)
    assert digest.hexdigest() == oracle['project_sha256'], (
        'numeric oracle must describe the identical committed CLI input project'
    )
    assert oracle['reference'] == 'native CLI, independent of wasm', (
        'numerical values must come from a native CLI run, never the wasm target'
    )
    report = dict(
        line.split('=', 1) for line in (FIXTURE / 'native-report.txt').read_text().splitlines()
    )
    assert report['status'] == oracle['status'] == 'done' and report['converged'] == 'true', (
        'native oracle must have completed and converged'
    )
    assert len(oracle['parameters']) == int(report['n_free']) == 16, (
        'native oracle must include every varied parameter of the LBCO HRPT project'
    )
    assert all(math.isfinite(value) and value != 0.0 for value in oracle['parameters'].values()), (
        'fit parity must exercise finite nonzero parameter values'
    )
    assert oracle['relative_tolerance'] <= 1e-9, (
        'wasm/native fit parity must retain the declared relative tolerance'
    )

    catalogue = json.loads((FIXTURE / 'catalogue-native.json').read_text())
    assert set(catalogue) == {'lbco', 'ncaf'}, (
        'Browser catalogue parity: each live fitting vehicle has its own native input pin'
    )
    for case, record in catalogue.items():
        project = ROOT / record['project']
        digest = hashlib.sha256()
        for path in sorted(experiment_blocks.source_files(project, root=ROOT)):
            digest.update(path.relative_to(project).as_posix().encode() + b'\0')
            digest.update(read_previous(path, root=ROOT))
        assert digest.hexdigest() == record['project_sha256'], (
            'Browser catalogue parity: every native regression pin binds its current input bytes'
        )
        assert record['reference'].startswith('Native CLI parity regression pin;'), (
            'Browser catalogue parity: native output is labelled as a regression pin'
        )
        fields = dict(
            line.split('=', 1)
            for line in (FIXTURE / f'catalogue-{case}-native-report.txt').read_text().splitlines()
            if '=' in line
        )
        assert fields['status'] == record['status'] == 'done' and fields['converged'] == 'true', (
            'Browser catalogue parity: native captures complete the same converged fit contract'
        )
        assert all(float(fields[key]) == value for key, value in record['parameters'].items()), (
            'Browser catalogue parity: parameter pins come from the retained native transcript'
        )
        assert all(
            float(fields[key]) == record[key]
            for key in ('iterations', 'rwp', 'reduced_chi_square')
        ), 'Browser catalogue parity: saved-fit metrics and iterations match the native transcript'

        operands = json.loads(
            (FIXTURE / 'catalogue_scientific' / f'{case}-native.json').read_text()
        )
        assert (
            operands['project'] == record['project']
            and operands['project_sha256'] == record['project_sha256']
        ), 'Browser catalogue parity: complete saved operands bind the same selected input'
        assert operands['reference'].startswith('Native CLI parity regression pin;'), (
            'Browser catalogue parity: complete saved operands are labelled regression pins'
        )
        assert (
            operands['relative_tolerance'] == 1e-9 and operands['absolute_tolerance'] == 1e-11
        ), 'Browser catalogue parity: complete operands retain the original numerical bounds'

        matrix = json.loads(
            (FIXTURE / 'catalogue_scientific' / f'{case}-conditioning.json').read_text()
        )
        raw = FIXTURE / 'catalogue_scientific' / f'{case}-conditioning-raw.json'
        assert hashlib.sha256(raw.read_bytes()).hexdigest() == matrix['raw_capture_sha256'], (
            'Browser catalogue parity: the uncertainty proof binds its retained native matrix'
        )
        assert uncertainty_tolerances(operands['scientific'], matrix), (
            'Browser catalogue parity: each saved uncertainty has its native conditioning bound'
        )


def test_toolchain_tasks_declare_reproducible_pins():
    manifest = tomllib.loads((ROOT / 'pixi.toml').read_text())
    tasks = {
        **manifest.get('tasks', {}),
        **{
            key: value
            for feature in manifest.get('feature', {}).values()
            for key, value in feature.get('tasks', {}).items()
        },
    }
    assert {'wasm-toolchain', 'wasm-build'} <= tasks.keys(), (
        'a clean runner must acquire and build both wasm kits through declared pixi tasks'
    )
    text = (ROOT / 'pixi.toml').read_text() + '\n'.join(
        path.read_text() for path in (ROOT / 'tools/ci').glob('*wasm*') if path.is_file()
    )
    assert '4.0.7' in text and '6.11.2' in text, (
        'Qt 6.11.2 and Emscripten exactly 4.0.7 must be declared toolchain pins'
    )
    aqt = [
        feature.get('pypi-dependencies', {}).get('aqtinstall')
        for feature in [manifest, *manifest.get('feature', {}).values()]
    ]
    assert any(value and '3.3.0' in str(value) and '==' in str(value) for value in aqt), (
        'aqtinstall 3.3.0 must be pinned as a pixi dependency'
    )
    assert 'wasm_singlethread' not in text and 'wasm_multithread' in text, (
        'toolchain acquisition covers the sole multithread kit without acquiring a serial kit'
    )


def test_webassembly_ci_builds_uploads_and_runs_the_browser_gate():
    workflow = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())
    jobs = workflow['jobs']
    build = jobs.get('build-webassembly')
    tests = jobs.get('test-webassembly')
    assert build and tests, 'CI must declare dedicated WebAssembly build and browser test jobs'
    assert 'build-webassembly' in tests.get('needs', []), (
        'The browser tests must depend on their WebAssembly build'
    )
    build_steps = build.get('steps', [])
    assert any('wasm-build' in step.get('run', '') for step in build_steps), (
        'CI must build through the same reproducible wasm pixi task'
    )
    assert any(
        'e04_t11' in step.get('run', '') and 'wasm-check' in step.get('run', '')
        for step in tests.get('steps', [])
    ), 'dedicated CI must execute the task browser checks; disabled desktop tests are insufficient'
    uploads = [step for step in build_steps if artifact_options(step).get('name') == 'edi-webapp']
    assert (
        len(uploads) == 1
        and uploads[0].get('uses') == STORE_ACTION
        and (artifact_options(uploads[0]).get('path') == 'build/wasm/site')
    ), 'CI publishes the exact combined static site through the checked store action'
    checker = (ROOT / 'tools/ci/wasm-check.sh').read_text()
    assert all(
        token in checker
        for token in (
            'export EDI_WASM_ZIP=',
            'export EDI_WASM_CLI_MULTITHREAD=',
            'python -m pytest',
        )
    ), 'dedicated wasm-check must supply the real zip and execute the delivery gates'
    triggers = workflow.get('on', workflow.get(True, {}))
    assert 'workflow_dispatch' in triggers and 'pull_request' in triggers, (
        'the wasm workflow must support both dispatch and PR execution'
    )


def test_web_build_adr_explains_prior_host_threading_and_gpl():
    documents = [
        path.read_text().lower()
        for path in (ROOT / 'docs').rglob('*.md')
        if 'adr' in path.as_posix().lower() and 'wasm' in path.read_text().lower()
    ]
    assert documents, 'must document the web host in an edi ADR'
    text = '\n'.join(documents)
    assert all(
        word in text for word in ('4.0.7', '6.11.2', 'single', 'thread', 'fallback', 'gpl')
    ), 'the web ADR must explain pinned tooling, both thread modes, automatic fallback and GPL'
    assert 'adr-0006' in text or 'adr-0009' in text or 'adr-0015' in text, (
        'the web ADR must identify the prior app host design it extends'
    )


def site_zip():
    explicit = os.environ.get('EDI_WASM_ZIP')
    if not explicit:
        pytest.skip('real zip delivery runs in app · WebAssembly via wasm-check')
    candidates = [Path(explicit)] if explicit else sorted((ROOT / 'build/wasm').glob('*.zip'))
    assert len(candidates) == 1 and candidates[0].is_file(), (
        'delivery requires one combined zip; set EDI_WASM_ZIP to the produced artifact'
    )
    return candidates[0]


def test_zip_contains_two_real_modules_loader_shim_and_licences():
    with zipfile.ZipFile(site_zip()) as archive:
        names = archive.namelist()
        assert len(names) == len(set(names)), (
            'static-site zip must not contain duplicate ambiguous entries'
        )
        assert all(
            not Path(name).is_absolute() and '..' not in Path(name).parts for name in names
        ), 'static-site zip paths must stay inside the published webapp folder'
        wasm = [name for name in names if name.endswith('.wasm')]
        assert len(wasm) == 1 and 'multithread' in wasm[0] and 'singlethread' not in wasm[0], (
            'zip carries exactly one multithread application and no serial artifact'
        )
        assert all(archive.read(name)[:8] == b'\0asm\x01\0\0\0' for name in wasm), (
            'shipped wasm entries must be actual wasm binaries'
        )
        assert any(Path(name).name == 'index.html' for name in names), (
            'zip must carry an automatic start page'
        )
        assert any(Path(name).name == 'qtloader.js' for name in names), (
            'zip must carry the Qt browser loader'
        )
        assert any(Path(name).name == 'coi-serviceworker.js' for name in names), (
            'header-less GitHub Pages hosting requires the isolation service worker'
        )
        assert any(
            name.lower().endswith('.js')
            and 'qtloader' not in name
            and 'coi-serviceworker' not in name
            for name in names
        ), 'zip must carry the generated application JavaScript'
        licences = [
            name for name in names if re.search(r'licen[cs]e|copying', name, re.IGNORECASE)
        ]
        assert licences and any(
            b'GNU GENERAL PUBLIC LICENSE' in archive.read(name)
            and b'Version 3' in archive.read(name)
            for name in licences
        ), 'distributed GPL-3.0 app must include the actual GPL v3 licence text'
        readmes = [name for name in names if Path(name).name.lower().startswith('readme')]
        assert readmes, 'zip must include its hosting README'
        text = '\n'.join(archive.read(name).decode() for name in readmes).lower()
        assert (
            ('cross-origin' in text or 'coop' in text)
            and 'multithread' in text
            and 'sharedarraybuffer' in text
        ), 'hosting README states threading, isolation and shared-memory requirements'


@pytest.mark.parametrize('mode', ['multithread'])
def test_each_build_has_browser_runtime_assets(mode):
    with zipfile.ZipFile(site_zip()) as archive:
        names = archive.namelist()
        # No directory spelling is prescribed: identify the build by its explicit thread label.
        selected = [
            name for name in names if mode in name.replace('-', '').replace('_', '').lower()
        ]
        assert any(name.endswith('.wasm') for name in selected), (
            'each thread variant must carry its own real wasm application'
        )
        assert any(name.endswith('.js') for name in selected), (
            'each thread variant must include JavaScript so the start page can launch it'
        )
