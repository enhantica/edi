# SPDX-License-Identifier: BSD-3-Clause
"""edi: labels, pages and examples name three descents, Combined last.

Text only, no build: run from the repository root (or put the file under ``tests/``).
"""

import json
import re
from pathlib import Path

ROOT = next(
    p
    for p in (Path.cwd(), *Path(__file__).resolve().parents)
    if (p / 'app/data/labels.tsv').is_file()
)
THREE = [('fast_descent', 'Fast descent'), ('ladder', 'Ladder'), ('combined', 'Combined')]
FORMER = ('auto', 'fast_descent_and_ladder')


def text(path):
    return (ROOT / path).read_text(encoding='utf-8')


def test_the_labels_name_the_three_descents_and_no_former_one():
    labels = dict(
        line.split('\t')[:2]
        for line in text('app/data/labels.tsv').splitlines()
        if line.startswith('minimizer.descent=')
    )
    assert labels == {f'minimizer.descent={token}': label for token, label in THREE}


def test_the_minimizer_page_lists_fast_descent_ladder_combined():
    page = text('website/surfaces/docs/application/analysis/minimizer.md')
    block = page.split('<!-- gui-options:guide-analysis-minimizer:minimizer.descent: -->')[
        1
    ].split('<!-- /gui-options -->')[0]
    assert block.strip().splitlines() == ['- Fast descent', '- Ladder', '- Combined']
    capture = json.loads(
        text('website/surfaces/docs/assets/gui/y2o3/guide-analysis-minimizer.json')
    )

    def options(node):
        if isinstance(node, dict):
            if node.get('uid') == 'minimizer.descent' and 'options' in node:
                yield [(o['token'], o['label']) for o in node['options']]
            for value in node.values():
                yield from options(value)
        elif isinstance(node, list):
            for value in node:
                yield from options(value)

    assert list(options(capture)) == [THREE]


def test_the_physics_table_and_the_assistant_text_have_three_rows():
    for path in (
        'website/surfaces/docs/physics/minimization.md',
        'data/assistant/skills/project-assistance/physics.md',
    ):
        lines = text(path).splitlines()
        start = lines.index('| Descent selector | Meaning |')
        rows = []
        for line in lines[start + 2 :]:
            if not line.startswith('| `'):
                break
            rows.append(line.split('`')[1])
        assert rows == [token for token, _ in THREE], path
        assert not any(
            f'`{word}`' in line for word in FORMER for line in lines[start : start + 6]
        ), path


def test_the_reference_pages_list_the_three_descents():
    whole = text('website/surfaces/docs/physics/catalogue.json')
    assert [
        line.split('"')[3]
        for line in whole.splitlines()
        if '"id"' in line and line.split('"')[3] in {*FORMER, *dict(THREE)}
    ][-3:] == [token for token, _ in THREE]
    assert '"id": "fast_descent_and_ladder"' not in whole
    models = text('website/surfaces/docs/physics/models.md')
    assert '| `combined` | least-squares' in models and '`fast_descent_and_ladder`' not in models
    parameters = text('website/surfaces/docs/physics/parameters.md')
    section = parameters.split('### Descent {#minimizer-descent}')[1].split('</section>')[0]
    assert [
        line.split('|')[1].strip()
        for line in section.splitlines()
        if line.startswith('| ') and '---' not in line
    ][1:] == [label for _, label in THREE]


def test_the_examples_that_need_both_methods_name_combined():
    for example in ('pd-xray-cwl_pbso4-lab', 'sc-neut-tof_taurine-senju'):
        analysis = text(f'docs/user/cli/{example}/project/analysis/analysis.edi')
        assert '_minimizer.descent combined\n' in analysis
    named = {
        line.split()[1]
        for path in (ROOT / 'docs/user').rglob('analysis.edi')
        for line in path.read_text(encoding='utf-8').splitlines()
        if line.startswith('_minimizer.descent ')
    }
    assert named <= {token for token, _ in THREE}


def test_the_guide_and_whats_new_say_what_happens_to_the_former_words():
    guide = text('docs/user/guides/complete-project-loading.md')
    (row,) = [line for line in guide.splitlines() if line.startswith('| `_minimizer.descent`')]
    assert '`combined` (Combined)' in row
    assert (
        'naming `auto`, `fast_descent_and_ladder` or `multistart_prune` loads as `combined`' in row
    )
    alone = 'in a sequential fit of one experiment, with fast descent alone'
    assert f'fits a point that starts from the point before it, {alone}' in row

    notes = text('docs/release-notes/next.md').splitlines()
    assert any('26.20 cannot open projects saved with Combined' in item for item in notes), (
        'The release notes warn that 26.20 cannot open a project saved with Combined'
    )
    assert any(
        'Combined replaces Auto and Fast descent and ladder' in item
        and 'scans that used Fast descent and ladder can end at other values' in item
        for item in notes
    ), 'The release notes connect the former descent choices with the changed scan results'

    migration = text('docs/user/guides/coming-from-26-20.md')
    combined_items = [
        ' '.join(item.replace('**', '').split())
        for item in re.findall(r'^- \*\*Combined\.\*\* (.+(?:\n  .+)*)', migration, re.MULTILINE)
    ]
    assert any(
        'whose descent was Auto or Fast descent and ladder is saved as Combined' in item
        and '26.20 refuses it' in item
        for item in combined_items
    ), 'The migration guide explains which older projects become unreadable in 26.20'
    assert any(
        'In a sequential fit of one experiment' in item
        and 'set to Fast descent and ladder' in item
        and 'each point that starts from the one before with fast descent alone' in item
        and 'these points can end at other values' in item
        for item in combined_items
    ), 'The migration guide explains which chained scan points can end at different values'
