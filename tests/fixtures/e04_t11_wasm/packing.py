"""Build the real web publication layout with independent transport payloads."""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

from tests.fixtures.native_process import environment_bash

ROOT = Path(__file__).resolve().parents[3]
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
    shared_intro = (
        'HomeSeasons.js',
        'DecemberIntro.js',
        'JanuarySnow.js',
        'JanuarySnowFrames.js',
    )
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


def pack_site(tmp_path, *, native=(), modes=('multithread',)):
    root = tmp_path / 'source'
    intro_assets = _stage_webapp_packer_inputs(root)
    toolchain = tmp_path / 'toolchain'
    node = toolchain / 'emsdk-4.0.7/node/transport/bin/node'
    node.parent.mkdir(parents=True)
    node.write_text('#!/bin/sh\nexit 0\n', newline='\n')
    node.chmod(0o755)
    # Transport inventory only: the real module/link validator has its own gates.
    for mode in modes:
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
        'The actual webapp packer must complete the independent transport inventory: ' + run.stderr
    )
    return root / 'build/wasm/site', intro_assets, env
