"""Owner 17dfac195: local conversion, skipped placeholders and strict publication."""

import ast
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tomllib
from pathlib import Path
from urllib.parse import unquote, urljoin, urlparse

import pytest
import yaml
from bs4 import BeautifulSoup

from tests.fixtures.public_verification import FEATURES, public_verification_source
from tests.fixtures.tutorial_cases.assistant_hub import local_page
from tests.fixtures.tutorial_cases.assistant_versions import USER_BASE
from tests.fixtures.tutorial_cases.contract import ROOT
from tests.fixtures.tutorial_cases.install_cell import python_syntax
from tests.fixtures.tutorial_cases.pipeline import executed_inputs, stage

UNRUN = '3.3'
RUN = '2.3'
UNRUN_CONTROL = 'pd-neut-cwl_lbco-hrpt'
RUN_CONTROL = 'pd-neut-cwl_cosio-d20'


def python_lessons():
    folder = ROOT / 'docs/user/lessons/records'
    records = (yaml.safe_load(path.read_text()) for path in sorted(folder.glob('*.yml')))
    return {
        record['id']: record['steps'] for record in records if 'python' in record['interfaces']
    }


@pytest.fixture(scope='module')
def mode_builds(tmp_path_factory):
    commit = subprocess.check_output(
        ['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], text=True
    ).strip()
    builds = {}
    for mode, flags in [
        ('local', []),
        ('strict', ['--require-outputs']),
        ('skip', ['--no-notebooks']),
        ('dev', ['--no-notebooks']),
    ]:
        root = stage(tmp_path_factory.mktemp('notebook-' + mode) / 'source')
        for source in (ROOT / 'docs/user/tutorials').glob('*.py'):
            shutil.copy2(source, root / 'docs/user/tutorials' / source.name)
        if mode in {'local', 'strict'}:
            templates = root / 'docs/user/tutorials'
            executed_inputs(root, unrun=UNRUN_CONTROL)
            notebooks = root / 'build/lessons'
            notebooks.mkdir(parents=True)
            for lesson, steps in python_lessons().items():
                template = UNRUN_CONTROL if lesson == UNRUN else RUN_CONTROL
                notebook = json.loads((templates / f'{template}.ipynb').read_text())
                notebook['cells'][0]['source'] += '\n\n' + '\n'.join(
                    f'{index}. <a id="{step["id"]}"></a>Fixture lesson step'
                    for index, step in enumerate(steps, start=1)
                )
                (notebooks / f'lesson-{lesson}.ipynb').write_text(json.dumps(notebook))
        result = subprocess.run(
            [
                sys.executable,
                str(root / 'website/build.py'),
                'surfaces',
                '--base-url',
                USER_BASE + ('dev/' if mode == 'dev' else ''),
                *flags,
            ],
            cwd=root,
            env={
                **os.environ,
                'GITHUB_ACTIONS': 'true',
                'GITHUB_WORKSPACE': str(root),
                'GITHUB_SHA': commit,
                'GITHUB_REF_NAME': 'main',
                'EDI_DOCS_REF': commit,
                'EDI_PREVIEW_PAGES_REF': '',
                'NO_COLOR': '1',
                'EDI_REQUIRE_RELEASED_LESSONS': '0',
            },
            capture_output=True,
            text=True,
            timeout=180,
            check=False,
        )
        (root / 'mode-build.log').write_text(result.stdout + result.stderr)
        builds[mode] = root, result
    return builds


def built_page(builds, mode, case):
    root, result = builds[mode]
    assert result.returncode == 0, (
        'Gate 3: the public '
        + mode
        + ' build must succeed without executing notebooks: '
        + result.stdout[-1500:]
        + result.stderr[-2500:]
    )
    page = root / 'website/_build/python/tutorials/lessons' / case / 'index.html'
    assert page.is_file(), 'Gate 3: local modes retain each declared tutorial URL'
    return BeautifulSoup(page.read_text(), 'html.parser')


def test_local_build_publishes_unrun_code_with_a_visible_not_run_note(mode_builds):
    soup = built_page(mode_builds, 'local', UNRUN)
    main = soup.select_one('main')
    assert main is not None and 'CONVERSION_MUST_NOT_EXECUTE' in main.get_text(), (
        'Gate 3: a local unrun page shows its actual input code without executing it'
    )
    notes = main.select('.admonition, [role=note]')
    assert any(
        re.search(r'not\s+run', note.get_text(' ', strip=True), re.IGNORECASE) for note in notes
    ), 'Gate 3: the local unrun page has a visible Not run notice'


def test_local_build_preserves_existing_outputs_and_hides_install_cells(mode_builds):
    soup = built_page(mode_builds, 'local', RUN)
    main = soup.select_one('main')
    assert main is not None and 'CONVERTED_OUTPUT_SENTINEL' in main.get_text(), (
        'Gate 3: permissive local conversion preserves the outputs that are present'
    )
    assert not any(
        token in main.get_text() for token in ['HIDDEN_INPUT_SENTINEL', 'HIDDEN_OUTPUT_SENTINEL']
    ), 'Gate 3: local conversion still omits every hide-in-docs input and output'


def test_strict_public_build_refuses_the_unrun_case_with_an_execution_instruction(mode_builds):
    _root, result = mode_builds['strict']
    output = result.stdout + result.stderr
    assert (
        result.returncode != 0 and f'lesson-{UNRUN}.ipynb' in output and 'lessons-run' in output
    ), 'Gate 3: --require-outputs refuses the actual unrun case and directs the user to run it'
    assert 'CONVERSION_MUST_NOT_EXECUTE' not in output, (
        'Gate 3: a strict build refuses missing outputs without running the raising control cell'
    )


def test_no_notebooks_build_has_placeholders_and_resolving_tutorial_navigation(mode_builds):
    root, _result = mode_builds['skip']
    assert not list((root / 'build/lessons').glob('*.ipynb')), (
        'Gate 3: the skip-mode witness really has no notebook files'
    )
    for case in python_lessons():
        soup = built_page(mode_builds, 'skip', case)
        main = soup.select_one('main')
        assert main is not None and re.search(
            r'skip|not\s+included|not\s+built', main.get_text(), re.IGNORECASE
        ), 'Gate 3: --no-notebooks writes a visible placeholder at every declared Python URL'
    site = root / 'website/_build'
    home = site / 'index.html'
    nav = BeautifulSoup(home.read_text(), 'html.parser').select_one('.md-nav--primary')
    assert nav is not None, 'Gate 3: a skipped-notebook build retains real site navigation'
    links = [link['href'] for link in nav.select('a[href]') if 'tutorial' in link['href']]
    assert links, 'Gate 3: skip mode retains tutorial navigation rather than deleting its links'
    for address in links:
        if not urlparse(address).netloc or address.startswith(USER_BASE):
            local_page(address, home, site)


@pytest.mark.parametrize('task', ['site-build', 'site-serve'])
def test_both_local_task_entry_points_expose_the_notebook_mode_switches(task):
    tasks = tomllib.loads((ROOT / 'pixi.toml').read_text())['tasks']
    definition = tasks[task]
    command = definition.get('cmd') if isinstance(definition, dict) else definition
    arguments = shlex.split(command) if isinstance(command, str) else list(command)
    if arguments[0] in {'python', 'python3'}:
        arguments[0] = sys.executable
    result = subprocess.run(
        [*arguments, '--help'], cwd=ROOT, capture_output=True, text=True, timeout=15, check=False
    )
    assert result.returncode == 0 and all(
        flag in result.stdout for flag in ['--require-outputs', '--no-notebooks']
    ), 'Gate 3: site-build and site-serve expose strict and skip modes through their real commands'


@pytest.mark.parametrize('filename', ['pages.yml', 'ci.yml'])
def test_publishing_and_ci_docs_checks_explicitly_require_notebook_outputs(filename):
    workflow = yaml.safe_load((ROOT / '.github/workflows' / filename).read_text())
    jobs = workflow['jobs']
    if filename == 'ci.yml':
        assert 'docs' in jobs, 'Gate 3: CI retains its documentation-check job'
        jobs = {'docs': jobs['docs']}
    commands = [step.get('run', '') for job in jobs.values() for step in job.get('steps', [])]
    site_commands = []
    for command in commands:
        for line in command.replace('\\\n', ' ').splitlines():
            if not line.lstrip().startswith(('pixi ', 'python ', 'python3 ')):
                continue
            arguments = shlex.split(line, comments=True)
            if not arguments:
                continue
            if (arguments[0] == 'pixi' and 'run' in arguments and 'site-build' in arguments) or (
                arguments[0] in {'python', 'python3'} and 'website/build.py' in arguments
            ):
                site_commands.append(arguments)
    assert site_commands and all(
        '--require-outputs' in command and '--no-notebooks' not in command
        for command in site_commands
    ), 'Gate 3: Pages and the CI docs check explicitly require outputs and never skip notebooks'


@pytest.mark.parametrize('mode', ['local', 'dev'])
def test_public_verification_html_opens_the_same_notebook_in_download_and_colab(  # noqa: PLR0914
    mode_builds, mode
):
    source, result = mode_builds[mode]
    output = source / 'website/_build'
    prefix = 'dev/' if mode == 'dev' else ''
    deployed = output / 'physics/verification'
    features = {
        public_verification_source(ROOT, case).stem: rows for case, rows in FEATURES.items()
    }
    assert {page.parent.name for page in deployed.glob('*/index.html')} == set(features), (
        'The emitted verification pages match the seven independently declared feature groups'
    )
    tracked = set(
        subprocess.check_output(['git', '-C', str(ROOT), 'ls-files', '-z'], text=True).split('\0')
    )
    for case, required_rows in features.items():
        page = deployed / case / 'index.html'
        main = BeautifulSoup(page.read_text(), 'html.parser').select_one('main')
        assert required_rows <= {
            cell.get_text(' ', strip=True) for cell in main.select('tbody tr td:first-child')
        }, 'Each emitted verification page lists the features it promises to check'
        download = next(
            (a for a in main.select('a[href]') if 'Download Notebook' in a.get_text()), None
        )
        colab = next(
            (a for a in main.select('a[href]') if 'Open in Google Colab' in a.get_text()), None
        )
        assert download and colab and download.has_attr('download'), (
            'The public HTML supplies both the notebook download and Open in Colab'
        )
        deploy_path = f'{prefix}assets/verification/{case}.ipynb'
        page_url = USER_BASE + prefix + page.parent.relative_to(output).as_posix() + '/'
        expected = output / f'assets/verification/{case}.ipynb'
        assert (
            urljoin(page_url, download['href']) == USER_BASE + deploy_path and expected.is_file()
        ), 'The browser resolves the download to the same case in the emitted site'
        parsed = urlparse(colab['href'])
        assert parsed.netloc == 'colab.research.google.com' and unquote(parsed.path) == (
            '/github/enhantica/edi-sites/blob/deploy-docs/' + deploy_path
        ), 'Colab opens that same notebook under its root or dev publication path'
        notebook = json.loads(expected.read_text())
        assert all(not cell.get('outputs') for cell in notebook['cells']), (
            'The emitted download starts with clean, unexecuted inputs'
        )
        code = '\n'.join(
            ''.join(cell['source']) for cell in notebook['cells'] if cell['cell_type'] == 'code'
        )
        tree = ast.parse(python_syntax(code))
        source_tree = ast.parse((ROOT / f'docs/user/verification/{case}.py').read_text())
        assert [ast.dump(node) for node in tree.body[-len(source_tree.body) :]] == [
            ast.dump(node) for node in source_tree.body
        ], 'The downloadable code belongs to the case named by the page'
        files = next(
            (
                ast.literal_eval(node.value)
                for node in ast.walk(tree)
                if isinstance(node, ast.Assign)
                and any(
                    isinstance(target, ast.Name) and target.id == 'FILES'
                    for target in node.targets
                )
            ),
            [],
        )
        assert files and set(files) <= tracked, 'The portable notebook fetches committed inputs'
        assert all(Path(path).suffix not in {'.dat', '.gss', '.raw', '.xye'} for path in files), (
            'The portable public notebook ships no measured diffraction files'
        )
    assert result.returncode == 0, (
        'The deployable verification site builds: ' + result.stderr[-2500:]
    )
