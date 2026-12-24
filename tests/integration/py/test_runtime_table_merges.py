"""Two branches that add tests join their runtime tables; what a merge can break is refused.

Every table here is prescribed: five cases, two of them in a nightly file and two in C++, in a
small repository that holds the real checker and the real merge rule.
"""

import importlib.util
import json
import shutil
import subprocess
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import load_workflow

ROOT = Path(__file__).resolve().parents[3]
TABLE = 'tests/per-pr-runtimes.tsv'
PR = 'tests/unit/py/test_a.py::test_one'
NIGHTLY = 'tests/system/py/test_nightly.py::test_whole[case]'
NATIVE = 'tests/unit/cpp/test_c.cpp::a "quoted" case'
KEPT = 'tests/unit/cpp/test_c.cpp::kept'
PARAMETER = 'tests/system/py/test_nightly.py::test_whole[second]'
OTHER = 'tests/unit/py/test_a.py::test_one[other]'
ROWS = {PR: 0.012, PARAMETER: 0.76, NIGHTLY: 0.75, NATIVE: 0.019, KEPT: 0.021}
SOURCES = {
    'tests/unit/py/test_a.py': 'def test_one():\n    pass\n',
    'tests/system/py/test_nightly.py': 'def test_whole(case):\n    pass\n',
    'tests/unit/cpp/test_c.cpp': 'TEST_CASE("a \\"quoted\\" case") {}\nTEST_CASE("kept") {}\n',
}
OLD_LINES = {
    'old-stored-count': '# inventory_measured = 3',
    'old-time': '# measured_utc = 2026-12-23T14:15:55Z',
    'old-note': '# Recorded from: a focused replay',
    'foreign-note': '# remember to measure this again',
}


class Repository:
    """A small repository with the real checker, its merge rule and a prescribed table."""

    def __init__(self, root):
        self.root = root
        checker = root / 'tools/checks/per_pr_runtimes.py'
        checker.parent.mkdir(parents=True)
        shutil.copy(ROOT / 'tools/checks/per_pr_runtimes.py', checker)
        shutil.copy(ROOT / '.gitattributes', root / '.gitattributes')
        for path, text in SOURCES.items():
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            (root / path).write_text(text, encoding='utf-8')
        groups = {
            'nightly-only': {'paths': ['tests/system/py/test_nightly.py']},
            'weekly-only': {'paths': []},
        }
        (root / 'tests/test-groups.json').write_text(json.dumps({'groups': groups}))
        spec = importlib.util.spec_from_file_location('runtime_table_under_merge', checker)
        self.bank = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.bank)
        self.table = root / TABLE
        self.write(ROWS)
        self.git('init', '-q', '-b', 'dev')
        self.commit('base')
        self.base = self.git('rev-parse', 'HEAD').strip()

    def git(self, *args):
        names = ('-c', 'user.name=test', '-c', 'user.email=test@example.invalid')
        return subprocess.run(
            ['git', *names, *args], cwd=self.root, check=True, capture_output=True, text=True
        ).stdout

    def commit(self, subject):
        self.git('add', '-A')
        self.git('commit', '-q', '-m', subject)

    def write(self, rows):
        self.table.write_text(self.bank.render_manifest(rows), encoding='utf-8')

    def audit(self):
        return self.bank.check_added(self.base)


@pytest.fixture
def repository(tmp_path):
    return Repository(tmp_path)


def test_two_branches_that_add_rows_join_without_a_conflict(repository, capsys):
    added = {
        branch: f'tests/unit/py/test_a.py::test_one_{branch}' for branch in ('first', 'second')
    }
    for branch, node in added.items():
        repository.git('checkout', '-q', '-b', branch, 'dev')
        repository.write({**ROWS, node: 0.02})
        repository.commit(branch)
    repository.git('merge', '-q', '--no-edit', 'first')
    assert repository.bank.load_manifest()[1] == {
        **ROWS,
        **dict.fromkeys(added.values(), 0.02),
    }, 'The joined table holds the rows of both branches once each'
    assert repository.audit() == 0, 'The joined table passes the audit of the next change'
    assert 'rows: 5 Python, 2 C++, 0 unmeasured' in capsys.readouterr().out, (
        'The audit counts the joined rows by itself'
    )


@pytest.mark.parametrize('node', [PR, NIGHTLY, NATIVE], ids=['pull-request', 'nightly', 'native'])
def test_a_row_lost_by_a_merge_is_named(repository, node, capsys):
    lost = {node, PARAMETER} if node == NIGHTLY else {node}
    repository.write({name: seconds for name, seconds in ROWS.items() if name not in lost})
    assert repository.audit() == 1, 'A test that is still there cannot lose its row'
    assert node in capsys.readouterr().err, 'The refusal names the lost row'
    path = repository.root / node.split('::')[0]
    path.write_text('TEST_CASE("kept") {}\n' if path.suffix == '.cpp' else '', encoding='utf-8')
    assert repository.audit() == 0, 'A row goes together with its removed test'


def test_a_doubled_row_is_refused(repository, capsys):
    with repository.table.open('a', encoding='utf-8') as table:
        table.write(f'0.500\t{PR}\n')
    assert repository.audit() == 1, 'One test cannot have two recorded runtimes'
    message = capsys.readouterr().err
    assert 'duplicate' in message and PR in message, 'The refusal names the doubled row'


@pytest.mark.parametrize('times', [('0.240', '1.310'), ('1.310', '0.240')], ids=['last', 'first'])
def test_a_doubled_module_cost_is_refused_and_the_longer_one_kept(repository, times, capsys):
    module = NIGHTLY.partition('::')[0]
    header, rows = repository.table.read_text(encoding='utf-8').split('\n\n', 1)
    lines = [f'# module-cost: {seconds}\t{module}' for seconds in times]
    repository.table.write_text('\n'.join([header, *lines, '', rows]), encoding='utf-8')
    assert repository.audit() == 1, 'One module cannot have two recorded costs'
    message = capsys.readouterr().err
    assert 'duplicate' in message and module in message, 'The refusal names the doubled module'
    assert repository.bank.rewrite() == 0, 'A table with a doubled module cost can be repaired'
    assert repository.bank.load_module_costs() == {module: 1.31}, (
        'The table does not say which cost is newer, so the longer one stays'
    )
    assert repository.bank.load_manifest()[1] == ROWS, 'The repair keeps every row'
    assert repository.audit() == 0, 'The repaired table passes'


@pytest.mark.parametrize('line', OLD_LINES.values(), ids=OLD_LINES)
def test_a_line_outside_the_fixed_header_is_refused_and_rewritten(repository, line, capsys):
    clean = repository.table.read_text(encoding='utf-8')
    header, rows = clean.split('\n\n', 1)
    repository.table.write_text(f'{header}\n{line}\n\n{rows}', encoding='utf-8')
    assert repository.audit() == 1, 'A line that differs between branches cannot enter the header'
    assert line in capsys.readouterr().err, 'The refusal names the foreign line'
    assert repository.bank.rewrite() == 0, 'A table with a foreign line can be written again'
    assert repository.table.read_text(encoding='utf-8') == clean, (
        'Writing again removes the foreign line and keeps every row'
    )


def _merge_that_drops(repository, node):
    """Join two branches and lose `node`, which the base does not have yet."""
    repository.git('checkout', '-q', '-b', 'change', 'dev')
    repository.write({**ROWS, node: 0.02})
    repository.commit('add a case')
    repository.git('checkout', '-q', '-b', 'other', 'dev')
    repository.write({**ROWS, OTHER: 0.03})
    repository.commit('add another case')
    repository.git('checkout', '-q', 'change')
    repository.git('merge', '-q', '--no-edit', '--no-commit', 'other')
    repository.write({**ROWS, OTHER: 0.03})
    repository.commit('join')
    return repository.git('rev-parse', 'HEAD').strip()


@pytest.mark.parametrize(
    'node',
    [
        'tests/system/py/test_nightly.py::test_whole[added]',
        'tests/unit/cpp/test_c.cpp::generated<int>',
    ],
    ids=['one-parameter', 'generated-native-name'],
)
def test_a_row_dropped_in_a_merge_commit_is_named_with_its_merge(repository, node, capsys):
    merge = _merge_that_drops(repository, node)
    assert not repository.bank.lost_rows(
        repository.base, set(repository.bank.load_manifest()[1])
    ), 'The source alone does not show this loss, so only the merge can'
    assert repository.audit() == 1, 'A row that only one side of the merge had cannot vanish'
    message = capsys.readouterr().err
    assert f'{node} (merge {merge[:12]})' in message, 'The refusal names the row and its merge'
    assert OTHER not in message, 'A row that the merge kept is not named'


def test_a_dropped_row_that_came_back_may_later_be_removed_on_purpose(repository):
    node = 'tests/system/py/test_nightly.py::test_whole[added]'
    _merge_that_drops(repository, node)
    repository.write({**ROWS, OTHER: 0.03, node: 0.02})
    repository.commit('put the row back')
    assert repository.audit() == 0, 'A row put back repairs the merge'
    repository.write({**ROWS, OTHER: 0.03})
    repository.commit('remove the case')
    assert repository.audit() == 0, 'A removal in a commit of its own is a change, not a loss'


def test_a_row_one_side_removed_stays_away_after_the_merge(repository):
    repository.git('checkout', '-q', '-b', 'change', 'dev')
    repository.write({name: seconds for name, seconds in ROWS.items() if name != PARAMETER})
    repository.commit('remove a case')
    repository.git('checkout', '-q', '-b', 'other', 'dev')
    repository.write({**ROWS, OTHER: 0.03})
    repository.commit('add another case')
    repository.git('checkout', '-q', 'change')
    repository.git('merge', '-q', '--no-edit', 'other')
    assert PARAMETER not in repository.bank.load_manifest()[1], (
        'The merge keeps the removal of one side'
    )
    assert repository.audit() == 0, 'A case that one side removed on purpose is not a loss'


def _shallow_runtime_checks(name, workflow):
    """Return the jobs that run the check of added rows, and those whose checkout lacks history."""
    found, shallow = [], []
    for job, body in workflow['jobs'].items():
        steps = body.get('steps', [])
        for index, step in enumerate(steps):
            if 'per_pr_runtimes.py --added-since' not in step.get('run', ''):
                continue
            found.append(f'{name}:{job}')
            depths = [
                str(before.get('with', {}).get('fetch-depth', '1'))
                for before in steps[:index]
                if before.get('uses', '').startswith('actions/checkout@')
                and not {'repository', 'path'} & set(before.get('with', {}))
            ]
            if depths != ['0']:
                shallow.append(f'{name}:{job}')
    return found, shallow


def test_the_job_that_checks_added_rows_has_the_history():
    """The check reads every merge of a change, which a shallow clone does not hold."""
    found, shallow = [], []
    for path in sorted((ROOT / '.github/workflows').glob('*.yml')):
        if '--added-since' in path.read_text(encoding='utf-8'):
            jobs, without = _shallow_runtime_checks(path.name, load_workflow(path))
            found += jobs
            shallow += without
    assert found, 'A job of CI checks that every added test has a recorded runtime'
    assert not shallow, 'Each job that runs the check of added rows checks out the whole history'


@pytest.mark.parametrize('given', [{'fetch-depth': 2}, {}], ids=['depth-2', 'default-depth'])
def test_a_runtime_check_after_a_shallow_checkout_is_named(given):
    check = 'pixi run python tools/checks/per_pr_runtimes.py --added-since "$BASE"'

    def workflow(options):
        checkout = {'uses': 'actions/checkout@v5', 'with': options}
        return {'jobs': {'runtimes': {'steps': [checkout, {'run': check}]}}}

    whole = _shallow_runtime_checks('ci.yml', workflow({'fetch-depth': 0}))
    assert whole == (['ci.yml:runtimes'], []), 'A checkout of the whole history is enough'
    assert _shallow_runtime_checks('ci.yml', workflow(given))[1] == ['ci.yml:runtimes'], (
        'A checkout of a few commits leaves out the merges that the check reads'
    )
