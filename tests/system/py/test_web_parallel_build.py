"""Exercise the real web build script with offline compiler transports."""

import copy
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.native_process import environment_bash

ROOT = Path(__file__).resolve().parents[3]


def build_namespace(tmp_path):
    tmp_path = tmp_path.resolve()
    root = tmp_path / 'edi'
    scripts = root / 'tools/ci'
    scripts.mkdir(parents=True)
    for name in ('wasm-build.sh', 'wasm-env.sh', 'wasm-assistant-check.sh'):
        shutil.copy2(ROOT / 'tools/ci' / name, scripts / name)
    (root / 'build').mkdir()
    sdk = root / 'qualified-sdk'
    (sdk / 'lib/cmake/crysta').mkdir(parents=True)
    (sdk / 'lib/cmake/crysta/crystaConfig.cmake').write_text('archive fixture\n')
    (scripts / 'crysta-compile.sh').write_text(
        'test "$*" = "--key wasm32" || exit 72\nprintf "qualified-wasm-recipe\\n"\n'
    )
    # The check of the files left to the browser is recorded, not run (ADR-0153).
    (scripts / 'portable_compile.py').write_text(
        'import json, os, sys\n'
        'with open(os.environ["BUILD_CALLS"], "a") as log:\n'
        '    print(json.dumps({"name": "portable", "args": sys.argv[1:]}), file=log)\n'
    )
    (scripts / 'crysta_sdk.py').write_text(
        'import json, os, sys\n'
        'from pathlib import Path\n'
        'args = sys.argv[1:]\n'
        'with open(os.environ["BUILD_CALLS"], "a") as log:\n'
        '    print(json.dumps({"name": "sdk", "args": args}), file=log)\n'
        'if args == ["pins", str(Path.cwd() / "pixi.toml")]:\n'
        '    print("a" * 40)\n'
        'elif args == ["fetch", "--platform", "wasm32", "--key", "qualified-wasm-recipe"]:\n'
        '    sdk = Path.cwd() / "qualified-sdk"\n'
        '    if not sdk.is_dir():\n'
        '        sys.exit("transport: missing qualified archive")\n'
        '    print("qualified archive", sdk, sep="\\n")\n'
        'else:\n'
        '    sys.exit(72)\n'
    )
    # At a desk the build first asks for the pinned archive; the request is recorded, not sent.
    (scripts / 'crysta_archives.py').write_text(
        'import json, os, sys\n'
        'with open(os.environ["BUILD_CALLS"], "a") as log:\n'
        '    print(json.dumps({"name": "archives", "args": sys.argv[1:]}), file=log)\n'
    )
    tools = tmp_path / 'toolchain'
    emsdk = tools / 'emsdk-4.0.7'
    bin_dir = emsdk / 'bin'
    bin_dir.mkdir(parents=True)
    (emsdk / '.edi-installed').write_text('4.0.7\n')
    (emsdk / 'emsdk_env.sh').write_text('export PATH="' + str(bin_dir) + ':$PATH"\n')
    (tools / 'eigen-3.4.0/share/eigen3/cmake').mkdir(parents=True)
    transport = """import json, os, pathlib, sys
name = pathlib.Path(sys.argv[0]).name
args = sys.argv[1:]
with open(os.environ['BUILD_CALLS'], 'a') as stream:
    names = ['CONDA_PREFIX','CC','CXX','CFLAGS','CXXFLAGS','CPPFLAGS','LDFLAGS',
             'DEBUG_CFLAGS','DEBUG_CXXFLAGS','DEBUG_CPPFLAGS',
             'CMAKE_CXX_COMPILER_LAUNCHER','CMAKE_C_COMPILER_LAUNCHER']
    record = dict(name=name,args=args,cwd=os.getcwd(),
                  executable=str(pathlib.Path(sys.argv[0]).resolve()),
                  env={k:os.environ[k] for k in names if k in os.environ})
    stream.write(json.dumps(record) + '\\n')
if name == 'emcc':
    print('4.0.7')
if '-B' in args:
    out = pathlib.Path(args[args.index('-B') + 1])
    (out / 'app').mkdir(parents=True, exist_ok=True)
    (out / 'app/edi_app.wasm').write_bytes(b'\\0asm\\1\\0\\0\\0')
    cache = out / 'CMakeCache.txt'
    if os.environ.get('EDI_TEST_WASM_DROP_GRAPH') == ('app' if name == 'qt-cmake.py' else 'core'):
        cache.unlink(missing_ok=True)
    else:
        prefix = next((a.split('=',1)[1] for a in args
                       if a.startswith('-DCMAKE_INSTALL_PREFIX=')),None)
        cache.write_text(json.dumps(dict(install=prefix)))
if name == 'cmake' and args and args[0] in ['--build','--install']:
    graph = pathlib.Path(args[1])
    cache = graph / 'CMakeCache.txt'
    if not cache.is_file():
        print('transport: missing configured graph',file=sys.stderr)
        sys.exit(71)
    if args[0] == '--install':
        prefix = pathlib.Path(json.loads(cache.read_text())['install'])
        (prefix / 'lib/cmake/crysta').mkdir(parents=True,exist_ok=True)
for arg in args:
    if arg.startswith('-DCMAKE_INSTALL_PREFIX='):
        pathlib.Path(arg.split('=', 1)[1]).mkdir(parents=True, exist_ok=True)
"""
    for name in ('emcc', 'emcmake', 'cmake'):
        executable = bin_dir / name
        executable.write_text('#!' + sys.executable + '\n' + transport, newline='\n')
        executable.chmod(0o755)
    for mode in ('multithread',):
        kit = tools / 'qt/6.11.2' / ('wasm_' + mode)
        (kit / 'lib/cmake/Qt6').mkdir(parents=True)
        (kit / 'lib/cmake/Qt6/QtPublicWasmToolchainHelpers.cmake').write_text(
            'set(QT_EMCC_RECOMMENDED_VERSION "4.0.7")\n'
        )
        (kit / 'bin').mkdir()
        stub = kit / 'bin/qt-cmake.py'
        stub.write_text(transport)
        (kit / 'bin/qt-cmake').write_text(
            'exec "' + sys.executable + '" "' + str(stub) + '" "$@"\n'
        )
    pack = scripts / 'wasm-pack.py'
    pack.write_text(
        'import json,os\n'
        "with open(os.environ['BUILD_CALLS'],'a') as f:\n"
        " f.write(json.dumps({'name':'pack','args':[],'cwd':os.getcwd()})+'\\n')\n"
    )
    (scripts / 'wasm-pack.sh').write_text('exec "' + sys.executable + '" "' + str(pack) + '"\n')
    calls = tmp_path / 'calls.jsonl'
    env = {
        **os.environ,
        'EDI_WASM_TOOLCHAIN': str(tools),
        'CONDA_PREFIX': str(tmp_path / 'host'),
        'BUILD_CALLS': str(calls),
        'EDI_WASM_CRYSTA_SRC': '',
    }
    env.pop('EDI_TEST_WASM_DROP_GRAPH', None)
    env.pop('CI', None)
    return root, scripts, env, calls


def run_build(namespace, modes):
    root, scripts, env, calls = namespace
    calls.unlink(missing_ok=True)
    result = subprocess.run(
        [environment_bash(), str(scripts / 'wasm-build.sh'), *modes],
        cwd=root,
        env=env,
        capture_output=True,
        text=True,
        check=False,
        timeout=3,
    )
    captured = (
        [json.loads(line) for line in calls.read_text().splitlines()] if calls.exists() else []
    )
    return result, captured


@pytest.fixture(scope='module')
def build_calls(tmp_path_factory):
    namespace = build_namespace(tmp_path_factory.mktemp('web-build-transports'))
    result, calls = run_build(namespace, ['multithread'])
    assert result.returncode == 0, (
        'The shipped kit reaches its actual offline build commands: ' + result.stderr
    )
    return calls


def test_the_files_left_to_the_browser_are_checked_after_the_app_build(build_calls):
    names = [call['name'] for call in build_calls]
    checks = [call['args'] for call in build_calls if call['name'] == 'portable']
    assert len(checks) == 1, (
        'The web build checks once that it read every file left to the browser'
    )
    options = dict(zip(checks[0][::2], checks[0][1::2], strict=True))
    assert Path(options.pop('--built')).parts[-2:] == ('multithread', 'app'), (
        'The check reads the build of the shipped kit'
    )
    assert options == {'--project': 'edi', '--target': 'edi_app', '--on': 'web/wasm'}, (
        'The check asks for the files of the web app'
    )
    assert names.index('portable') > max(i for i, name in enumerate(names) if name == 'cmake'), (
        'The check follows the build that reads the files'
    )


def test_each_kit_selects_its_own_engine_backend_and_simd(build_calls):
    assert [
        call['args']
        for call in build_calls
        if call['name'] == 'sdk' and call['args'][0] == 'fetch'
    ] == [['fetch', '--platform', 'wasm32', '--key', 'qualified-wasm-recipe']], (
        'The shipped kit fetches exactly one qualified WebAssembly archive'
    )
    assert [call['args'] for call in build_calls if call['name'] in {'archives', 'sdk'}] == [
        ['pins', str(Path(build_calls[0]['cwd']) / 'pixi.toml')],
        ['desk', 'wasm32'],
        ['fetch', '--platform', 'wasm32', '--key', 'qualified-wasm-recipe'],
    ], 'A build at a desk brings the pinned WebAssembly archive once, before it is read'
    assert all(call['name'] != 'emcmake' for call in build_calls), (
        'Web assembly must not configure an engine on the app runner'
    )


def test_app_pthread_pool_is_preallocated_and_sized_for_the_engine(build_calls):
    apps = [call['args'] for call in build_calls if call['name'] == 'qt-cmake.py']
    assert len(apps) == 1, (
        'The multithread Qt kit must configure through their actual kit launcher'
    )
    threaded = next(flags for flags in apps if any('/multithread/' in flag for flag in flags))
    text = ' '.join(threaded)
    assert 'PTHREAD_POOL_SIZE' in text, (
        'Multithread kit must preallocate enough pthread workers for its engine'
    )
    assert 'hardwareConcurrency' in text, (
        'Browser worker allocation must follow the device core count'
    )


def require_physical_build_calls(calls, namespace, physical, *, modes=('multithread',)):
    root, _scripts, env, _log = namespace
    build_events = [c for c in calls if c['name'] in {'emcmake', 'qt-cmake.py', 'cmake'}]
    expected = [
        (launcher, operation, physical / mode / 'app')
        for mode in modes
        for launcher, operation in (('qt-cmake.py', '-B'), ('cmake', '--build'))
    ]
    assert len([c for c in calls if c['name'] == 'sdk' and c['args'][0] == 'fetch']) == len(
        modes
    ), 'Both cold and cached app graphs bind the qualified archive'
    assert len(build_events) == len(expected), (
        'No configured/build/installed graph step is omitted or duplicated'
    )
    for call, (name, operation, graph) in zip(build_events, expected, strict=True):
        assert call['name'] == name, (
            'The shipped kit retain configure/build/install order and actual launchers'
        )
        args = call['args']
        graph_arg = args[args.index(operation) + 1]
        assert graph_arg == str(graph), (
            'Every CMake graph argument uses its actual physical per-kit directory'
        )
        assert str(Path(graph_arg).resolve()) == graph_arg, (
            'A logical alias is not a physical graph argument'
        )
        assert graph.is_dir() and (graph / 'CMakeCache.txt').is_file(), (
            'Each build/install uses an actually configured graph'
        )
        assert call['cwd'] == str(root.resolve()), (
            'The actual source working directory is preserved'
        )
        assert call['env'] == {}, (
            'Host compiler/launcher/Conda flags cannot leak into target configuration'
        )
        mode = graph.parent.name
        prefix = graph.parent / 'crysta-prefix'
        if name == 'qt-cmake.py':
            assert {
                '-DCMAKE_BUILD_TYPE=Release',
                '-DEDI_BUILD_APP=ON',
                '-DEDI_BUILD_BINDINGS=OFF',
            } <= set(args), 'Target app mode stays unchanged'
            tools = Path(env['EDI_WASM_TOOLCHAIN'])
            assert call['executable'] == str(
                tools / 'qt/6.11.2' / ('wasm_' + mode) / 'bin/qt-cmake.py'
            ), 'Each app graph uses its own actual Qt kit launcher'
            assert '-Dcrysta_DIR=' + str(prefix / 'lib/cmake/crysta') in args, (
                'The app links its physical native prefix'
            )
            assert '-DQT_HOST_PATH=' + env['CONDA_PREFIX'] in args, (
                'The exact host prefix survives as a CMake argument'
            )
            assert '-DQT_HOST_PATH_CMAKE_DIR=' + env['CONDA_PREFIX'] + '/lib/cmake' in args, (
                'Required: require physical build calls.'
            )
            assert '-DEigen3_DIR=' + str(tools / 'eigen-3.4.0/share/eigen3/cmake') in args, (
                'Required: require physical build calls.'
            )
            if env.get('EDI_GUI_COMPONENTS_SRC'):
                assert (
                    '-DFETCHCONTENT_SOURCE_DIR_GUI_COMPONENTS=' + env['EDI_GUI_COMPONENTS_SRC']
                    in args
                ), 'Required: require physical build calls.'
            assert (
                '-DEDI_WORKER_OWNER_THREAD=' + ('OFF' if mode == 'multithread' else 'ON') in args
            ), 'Required: require physical build calls.'
        else:
            assert args[0] == operation, (
                'A build/install graph cannot be routed through another operation'
            )
            if operation == '--build' and graph.name == 'app':
                assert args[2:] == ['--target', 'edi_app', '-j', '2'], (
                    'The actual target app is built'
                )


@pytest.fixture(scope='module', params=['direct', 'symlink-parent'])
def physical_build_runs(request, tmp_path_factory):
    namespace = build_namespace(tmp_path_factory.mktemp('physical-web-' + request.param))
    root, _scripts, env, _log = namespace
    host = root.parent / 'host prefix'
    gui = root.parent / 'gui source'
    host.mkdir()
    gui.mkdir()
    env.update(CONDA_PREFIX=str(host), EDI_GUI_COMPONENTS_SRC=str(gui))
    physical = root / 'build/wasm' if request.param == 'direct' else root.parent / 'physical wasm'
    physical.mkdir()
    if request.param == 'symlink-parent':
        (root / 'build/wasm').symlink_to(physical, target_is_directory=True)
        assert (root / 'build/wasm').is_symlink(), (
            'The real alias escape is armed, not a copied directory'
        )
    assert not (physical / 'multithread').exists() and not (physical / 'singlethread').exists(), (
        'The first invocation really starts with cold per-kit graphs'
    )
    for name in [
        'CC',
        'CXX',
        'CFLAGS',
        'CXXFLAGS',
        'CPPFLAGS',
        'LDFLAGS',
        'DEBUG_CFLAGS',
        'DEBUG_CXXFLAGS',
        'DEBUG_CPPFLAGS',
        'CMAKE_CXX_COMPILER_LAUNCHER',
        'CMAKE_C_COMPILER_LAUNCHER',
    ]:
        env[name] = 'transport-host-only'
    first, cold = run_build(namespace, ['multithread'])
    assert first.returncode == 0, 'The cold kit must complete offline transport: ' + first.stderr
    keys = {
        mode: (physical / mode / 'crysta-prefix/.edi-wasm-key').read_bytes()
        for mode in ['multithread']
    }
    second, warm = run_build(namespace, [])
    assert second.returncode == 0, (
        'The ordinary no-argument cached build reaches packaging: ' + second.stderr
    )
    return namespace, physical.resolve(), cold, warm, keys


@pytest.mark.parametrize('cached', [False, True])
def test_normal_wasm_graph_arguments_are_physical_for_both_kits(physical_build_runs, cached):
    namespace, physical, cold, warm, keys = physical_build_runs
    calls = warm if cached else cold
    require_physical_build_calls(calls, namespace, physical)
    pack = [i for i, call in enumerate(calls) if call['name'] == 'pack']
    assert pack == ([len(calls) - 1] if cached else []), (
        'Default invocation packs once after completion; explicit multithread does not pack'
    )
    for mode, key in keys.items():
        path = physical / mode
        assert (path / 'crysta-prefix/.edi-wasm-key').read_bytes() == key, (
            'Cached graphs retain their exact engine key'
        )
        expected = 'crysta ' + 'a' * 40 + ' qualified-wasm-recipe\n'
        assert (path / 'crysta-prefix/lib/cmake/crysta/crystaConfig.cmake').read_text() == (
            'archive fixture\n'
        ), 'The physical prefix must contain the files delivered by the qualified archive'
        assert key == expected.encode(), (
            'Physical addressing does not change source/kit/Emscripten/Eigen/backend identity'
        )
        assert (path / 'app/app/CRYSTA_SOURCE_SHA').read_text() == 'a' * 40 + '\n', (
            'Required: normal wasm graph arguments are physical for both kits.'
        )


@pytest.mark.parametrize(
    'seam',
    [
        'core-configure',
        'app-configure',
        'core-build',
        'core-install',
        'app-build',
        'install-prefix',
        'package-prefix',
    ],
)
def test_physical_graph_gate_refuses_each_logical_argument_escape(physical_build_runs, seam):
    namespace, physical, cold, _warm, _keys = physical_build_runs
    require_physical_build_calls(cold, namespace, physical)
    changed = copy.deepcopy(cold)
    root = namespace[0]
    physical_mode = str(physical / 'multithread')
    logical = str(root / 'build/wasm/../wasm/multithread')
    if seam in {'core-configure', 'core-build', 'core-install', 'install-prefix'}:
        launcher, args = {
            'core-configure': ('emcmake', ['cmake', '-B', logical + '/crysta']),
            'core-build': ('cmake', ['--build', logical + '/crysta']),
            'core-install': ('cmake', ['--install', logical + '/crysta']),
            'install-prefix': ('emcmake', ['cmake', '-DCMAKE_INSTALL_PREFIX=' + logical]),
        }[seam]
        changed.insert(2, {'name': launcher, 'args': args})
    else:
        launcher = 'cmake' if seam == 'app-build' else 'qt-cmake.py'
        call = next(row for row in changed if row['name'] == launcher)
        args = call['args']
        index = (
            next(i for i, arg in enumerate(args) if arg.startswith('-Dcrysta_DIR='))
            if seam == 'package-prefix'
            else args.index('-B') + 1
            if seam == 'app-configure'
            else 1
        )
        args[index] = args[index].replace(physical_mode, logical, 1)
    assert changed != cold, 'Each argument counterfeit really reaches its actual command slot'
    with pytest.raises(AssertionError):
        require_physical_build_calls(changed, namespace, physical)


@pytest.mark.parametrize('drop', ['core', 'app'])
def test_missing_actual_configuration_cannot_publish_an_app_or_pack(tmp_path, drop):
    namespace = build_namespace(tmp_path)
    if drop == 'core':
        shutil.rmtree(namespace[0] / 'qualified-sdk')
    else:
        namespace[2]['EDI_TEST_WASM_DROP_GRAPH'] = 'app'
    result, calls = run_build(namespace, [])
    expected = 'missing qualified archive' if drop == 'core' else 'missing configured graph'
    assert result.returncode == (1 if drop == 'core' else 71) and expected in result.stderr, (
        'The actual invocation must fail at the missing archive or app graph'
    )
    assert any(c['name'] == 'cmake' and c['args'][0] == '--build' for c in calls) is (
        drop == 'app'
    ), 'A missing archive blocks the app build before any compiler work'
    assert not any(c['name'] == 'pack' for c in calls), (
        'A missing graph never reaches normal publication'
    )
    assert not (namespace[0] / 'build/wasm/multithread/app/app/CRYSTA_SOURCE_SHA').exists(), (
        'An unsuccessful app build cannot receive the normal source-identity marker'
    )


@pytest.mark.parametrize(
    'modes',
    [
        ['singlethread'],
        ['not-a-kit'],
        ['multithread', 'singlethread'],
        ['multithread', 'multithread'],
    ],
)
def test_unknown_kit_refuses_before_any_configuration(tmp_path, modes):
    namespace = build_namespace(tmp_path)
    result, calls = run_build(namespace, modes)
    assert result.returncode != 0 and 'multithread' in result.stderr, (
        'The original kit refusal stays visible'
    )
    assert calls == [], 'The intended mode refusal happens before any CMake/kit/pack execution'


@pytest.mark.parametrize('mode', ['multithread'])
def test_explicit_individual_kit_keeps_its_own_physical_graph_and_no_pack(tmp_path, mode):
    namespace = build_namespace(tmp_path)
    root = namespace[0]
    physical = root.parent / 'physical wasm'
    physical.mkdir()
    (root / 'build/wasm').symlink_to(physical, target_is_directory=True)
    result, calls = run_build(namespace, [mode])
    assert result.returncode == 0, 'The individual public kit mode completes: ' + result.stderr
    require_physical_build_calls(calls, namespace, physical.resolve(), modes=[mode])
    assert not any(c['name'] == 'pack' for c in calls), 'An explicit kit does not publish the site'
    other = 'singlethread'
    assert not (physical / other).exists(), (
        'An explicit kit never configures or writes its sibling graph'
    )
