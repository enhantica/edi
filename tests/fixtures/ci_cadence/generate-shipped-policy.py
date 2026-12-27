"""Capture the CI policy of a published edi release; never read candidate files.

The inventory starts from the names in the picture that the release itself carries. A name stays
while the release still has the test, or while identity_migrations.py names what replaced it.
A name that the release has in another file needs an entry there. The rest is written to
names-gone-in-26.20.txt, each with the reason why it may be gone.
"""

import json
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))

from tests.fixtures.ci_cadence.identity_migrations import MIGRATIONS  # noqa: E402
from tests.fixtures.ci_cadence.inventory import cpp_cases, identity  # noqa: E402

HERE = Path(__file__).parent
BASE = json.loads((HERE / 'baseline.json').read_text())
RELEASE = 'e5a3178b29fdc5535a5df3017e55104ff2d28046'  # 26.20
# The last commit whose runtime table still spells the C++ cases.
SPELLED = '19a125cdd54f45d018c8f8610cbe75c4bbac0010'
FILES = [
    '.github/workflows/ci.yml',
    'tests/test-groups.json',
    'pixi.toml',
    'tools/ci/system-tests-part.sh',
]


def git(*args):
    return subprocess.run(
        ['/usr/bin/git', '-C', str(ROOT), *args], capture_output=True, text=True, check=False
    )


def read(path, commit=RELEASE):
    answer = git('show', commit + ':' + path)
    return answer.stdout if answer.returncode == 0 else None


def table(commit):
    return [
        line.split('\t', 1)[1]
        for line in read('tests/per-pr-runtimes.tsv', commit).splitlines()
        if '\t' in line and not line.startswith('#')
    ]


# Why each test may be gone. A test without a line here stops the generator.
CREATED = 'edi builds crysta in its own CI (ADR-0083), so no job looks for a finished artifact'
DESK = 'a desk builds crysta from its own checkout (ADR-0083), so no login is used'
JOINT = 'the joint mode fits a scan now: test_joint_mode_over_declared_scan_writes_every_point'
THREADS = 'the web app has the multithreaded build only (ADR-0023)'
REASONS = {
    'test_artifact_transport_never_aliases_another_address': CREATED,
    'test_history_selectors_are_required_to_receive_complete_records': CREATED,
    'test_intermediate_stale_pin_builds_the_current_branch_artifact': CREATED,
    'test_selected_head_warm_cache_reproves_the_addressed_producer': CREATED,
    'test_artifact_pin_is_committed_then_consumed_without_publication': CREATED,
    'test_pin_listings_require_every_distinct_record_on_every_page': CREATED,
    'test_ship_check_compares_every_released_archive_and_never_rewrites_pin': CREATED,
    'test_unavailable_selected_artifact_never_borrows_an_available_decoy': CREATED,
    'test_artifact_substitutions_refuse_after_the_matching_control': CREATED,
    'test_matching_pr_artifact_is_usable_before_the_whole_run_finishes': CREATED,
    'test_missing_desktop_login_refuses_without_disclosing_output': DESK,
    'test_sdk_uses_cli_login_when_no_token_was_exported': DESK,
    'test_joint_mode_over_declared_scan_refuses_before_outputs': JOINT,
    'test_joint_mode_cannot_be_selected_in_a_scan_project': JOINT,
    'test_display_precision_is_independent_of_cell_clip_width': (
        'the function takes the number of digits in place of the cell width: no width reaches it'
    ),
    'test_every_executing_project_runs_every_pinned_variant_from_project_data': (
        'the examples dropped the linear-snap and multistart variants; each strategy still runs '
        'in test_each_registered_id_routes_through_cli_and_project_analysis'
    ),
    'test_each_build_has_browser_runtime_assets': THREADS,
    'test_wasm_cli_fit_matches_the_native_cli': THREADS,
}


def main():
    names = table(RELEASE)
    listed = {identity(name) for name in names}
    elsewhere = {name.partition('::')[2]: name.partition('::')[0] for name in names}
    sources, kept, dropped, gone = {}, [], [], defaultdict(list)
    before = json.loads(read('tests/fixtures/ci_cadence/shipped-policy.json'))
    spelled = {identity(name): name for name in table(SPELLED)}
    for node in before['nodes']:
        path, _, name = spelled.get(node, node).partition('::')
        if node in listed or node in MIGRATIONS:
            kept.append(node)
            continue
        if path not in sources:
            sources[path] = read(path)
        source = sources[path]
        if source and path.endswith('.cpp') and node in cpp_cases(path, source):
            kept.append(node)
            continue
        if name in elsewhere:
            sys.exit(f'{path}::{name} is in {elsewhere[name]}: name it in identity_migrations.py')
        function = name.split('[')[0]
        if function not in REASONS:
            sys.exit(f'{path}::{name} is gone: name its successor or the reason')
        dropped.append(node)
        gone[path, REASONS[function]].append(name)
    snapshot = {
        'repo': BASE['repo'],
        'commit': RELEASE,
        'role': 'regression inputs from release 26.20; the inventory keeps the names '
        'accepted before that the release still has',
        'nodes': kept,
        'gone': dropped,
        'files': {path: read(path) for path in FILES},
        'execution_sources': {path: read(path) for path in BASE['execution_sources']},
    }
    (HERE / 'shipped-policy.json').write_text(json.dumps(snapshot, indent=2) + '\n')
    lines = [
        (
            f'# {sum(map(len, gone.values()))} accepted test names that release 26.20 '
            f'({RELEASE[:9]}) no longer has.'
        ),
        '# Written by generate-shipped-policy.py.',
    ]
    for (path, why), names in sorted(gone.items()):
        lines += ['', f'{path}: {why} ({len(names)})', *('  ' + name for name in names)]
    (HERE / 'names-gone-in-26.20.txt').write_text('\n'.join(lines) + '\n')
    print(len(kept), 'kept,', sum(map(len, gone.values())), 'gone')


if __name__ == '__main__':
    main()
