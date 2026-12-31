"""Observe the desktop fit report as rendered tables and links."""

import json
import re
from html import unescape

from tests.system.py import test_e11_t5_dev_native_integration as native

CARD_ROOTS = """objects.filter(item => String(item).includes('AssistantFitReport'))"""

CHAT_ROOTS = """[objects.find(item => item.objectName === 'assistant.messages').contentItem]"""

EXPANDED_FIT_ROOTS = """(() => {
    let step = objects.find(o => o.visible && o.checked
        && o.objectName === 'assistant.activity.toggle'
        && o.text === 'Run Auto fit');
    while (step && !step.rowId)
        step = step.parent;
    return step ? [step.parent && step.parent.rowId === step.rowId ? step.parent : step] : [];
})()"""

STAGE_TITLE = re.compile(r'^Step ([1-9]\d*): (\S.*)')


def report_documents(actor, folder, roots):
    folder.mkdir()
    files = native.qml(
        actor,
        f"""(function (directory) {{
            const objects = testAppObjects.snapshot();
            const items = {roots};
            const documents = [];
            for (let i = 0; i < items.length; ++i) {{
                const row = items[i];
                if (!row.visible)
                    continue;
                items.push(...row.children);
                if (typeof row.getText !== 'function' || !row.length || !row.textDocument)
                    continue;
                const file = 'chat-' + i + '.html';
                row.textDocument.saveAs(directory + '/' + file);
                documents.push(file);
            }}
            return documents;
        }})({json.dumps(folder.as_uri())})""",
    )
    return [(folder / name).read_text(encoding='utf-8') for name in files]


def text_content(html):
    return ' '.join(unescape(re.sub(r'<[^>]+>', ' ', html)).split())


def tags(html, tag):
    return re.findall(rf'<{tag}\b[^>]*>(.*?)</{tag}>', html, re.IGNORECASE | re.DOTALL)


def stage_presentation(text):
    title, *details = text.partition(': χ² ')[0].split(' · ')
    notes = []
    for detail in details:
        if re.match(r'^(χ²|(?:Joint )?Iteration\b|Preparing\b|Fitting\b|Finishing\b)', detail):
            break
        notes.append(detail)
    return title, ' · '.join(notes)


def shown_stage(text):
    title, _ = stage_presentation(text)
    match = STAGE_TITLE.fullmatch(title)
    assert match, f'Each visible fit stage must give its number and what it adds. Read {text!r}'
    return int(match[1]), tuple(term.strip().casefold() for term in match[2].split(','))


def report_anchors(html):
    return [
        match
        for match in re.finditer(r'<a\b[^>]*href="([^"]+)"[^>]*>(.*?)</a>', html, re.DOTALL)
        if unescape(match[1]) == 'edi:report'
        or re.search(r'\breport\b', text_content(match[2]), re.IGNORECASE)
    ]


def report_link(documents):
    links = set()
    for doc in documents:
        body = tags(doc, 'body')
        if not body or not tags(body[0], 'table'):
            continue
        for match in report_anchors(body[0]):
            assert not text_content(body[0][match.end() :]), (
                'The Report page link must end the chat fit report'
            )
            links.add(unescape(match[1]))
    assert len(links) <= 1, 'All visible fit report links must lead to the same Report page'
    return next(iter(links), None)


def report_tables(documents):
    return [
        [[text_content(cell) for cell in tags(row, r't[dh]')] for row in tags(table, 'tr')]
        for doc in documents
        for table in tags(doc, 'table')
    ]


def stage_cells(tables):
    matches = [
        table for table in tables if table and table[0] and table[0][0].casefold() == 'step'
    ]
    assert len(matches) == 1, 'The rendered fit report must have one table of steps'
    return [row[0] for row in matches[0][1:]]


def fit_stage_numbers(fits):
    numbers = []
    stage = None
    for fit in fits:
        current = (fit['stage'], fit['stage_index'])
        previous = numbers[-1] if numbers else 0
        numbers.append(previous + (current != stage))
        stage = current
    return numbers


def assert_attempt_labels(cells, fits):
    labels = [shown_stage(cell) for cell in cells]
    numbers = fit_stage_numbers(fits)
    assert [number for number, _ in labels] == numbers, (
        'Each fit attempt must have a row, with the same stage number on every click of a stage'
    )
    titles = {}
    for cell, fit, number in zip(cells, fits, numbers, strict=True):
        title, note = stage_presentation(cell)
        assert titles.setdefault(number, title) == title, (
            f'Every click of stage {number} must retain the full heading {titles[number]}'
        )
        if fit['kind'] in {'retry', 'cell'}:
            marker = r'\bretry\b' if fit['kind'] == 'retry' else r'\bcell[- ]first\b'
            assert re.search(marker, note, re.IGNORECASE), (
                f'{title} must explain its {fit["kind"]} click in the attempt note'
            )


def assert_no_parameter_listing(documents, tables):
    assert not any(
        re.search(r'\bParameter\s*\|\s*(?:Start\s*\|\s*)?Value\b', text_content(doc))
        for doc in documents
    ), 'The chat fit report must omit the full parameter-value listing even in plain text'
    assert not any(
        table
        and table[0]
        and table[0][0].casefold() == 'parameter'
        and any(cell.casefold() == 'value' for cell in table[0][1:])
        for table in tables
    ), 'The chat fit report must omit the full parameter-value table'


def assert_report_tables(documents, report):
    tables = report_tables(documents)
    assert_no_parameter_listing(documents, tables)
    by_heading = {table[0][0].casefold(): table for table in tables if table and table[0]}

    stages = by_heading.get('step', [])
    assert stages and {'iterations', 'outcome'} <= {cell.casefold() for cell in stages[0]}, (
        'The chat must keep the rendered table of steps with its iterations and outcomes'
    )
    cells = stage_cells(tables)
    if report.get('fits_indexed') is True:
        assert_attempt_labels(cells, report['fits'])
    else:
        listed = [shown_stage(cell) for cell in cells]
        expected_count = sum(
            stage['status'] != 'skipped' and not stage.get('kept_weak')
            for stage in report['stages']
        )
        if report.get('one_fit') and report['one_fit']['status'] != 'skipped':
            expected_count += 1
        assert [number for number, _ in listed] == list(range(1, expected_count + 1)), (
            'The chat report must number each recorded stage in order'
        )

    if report.get('rwp') is not None or report.get('trial'):
        agreement = by_heading.get('agreement', [])
        assert len(agreement) > 1 and any('%' in cell for cell in agreement[-1][1:]), (
            'The chat fit report must keep measured agreement in a rendered table'
        )
        rwp = report.get('rwp')
        if rwp is not None:
            columns = [
                i for i, cell in enumerate(agreement[0]) if cell.casefold() in {'rwp', 'wr(f²)'}
            ]
            assert len(columns) == 1, (
                'The final agreement table must label the weighted agreement factor'
            )
            value = re.fullmatch(r'(\d+)(?:\.(\d+))?\s*%', agreement[-1][columns[0]])
            assert value, 'The final weighted agreement must be printed as a percentage'
            digits = value[2] or ''
            displayed = float(value[1] + '.' + digits)
            assert abs(displayed - 100 * rwp) <= 0.5 * 10 ** -len(digits) + 1e-10, (
                'The displayed final weighted agreement must match the fit to its printed digits'
            )
    if report.get('held'):
        held = by_heading.get('held', [])
        assert len(held) == len(report['held']) + 1 and all(
            len(row) == 3 and row[0] and row[2] for row in held[1:]
        ), 'The chat fit report must give each held term and its reason in the held table'
    return [stage_presentation(cell)[0] for cell in cells]


def open_report_link(actor, link):
    return native.qml(
        actor,
        f"""(function (link) {{
            const items = testAppObjects.snapshot().filter(o =>
                o.visible && typeof o.linkActivated === 'function' && o.length);
            for (const item of items) {{
                for (let i = 0; i < item.length; ++i) {{
                    const rect = item.positionToRectangle(i);
                    if (item.linkAt(rect.x + 1, rect.y + rect.height / 2) === link) {{
                        item.linkActivated(link);
                        return true;
                    }}
                }}
            }}
            return false;
        }})({json.dumps(link)})""",
    )
