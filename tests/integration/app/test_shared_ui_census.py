"""Shared control policy and popup icons, from the product's UI rules."""

import hashlib
import json
import re
from pathlib import Path

import pytest

from tests.integration.cmake.check_gui_base import cached_source
from tests.integration.py.test_table_and_about_contract import properties, qml_objects, tokens

ROOT = Path(__file__).resolve().parents[3]
QML = ROOT / 'app/qml'
DEFERRED = json.loads((ROOT / 'tests/fixtures/shared_ui/deferred.json').read_text())
SHARED_TOOLTIP = 'app/qml/Base/Gui/Elements/ToolTip.qml'
SLIDER = 'app/qml/Base/Gui/Elements/Slider.qml'
CHART_READINGS = {'app/qml/Components/CorrelationChart.qml', 'app/qml/Components/KVectorPopup.qml'}
PINNED_GUIDE = 'base/Gui/Components/GuideWindow.qml'


def pinned_gui():
    cmake = (ROOT / 'cmake/EdiGuiBase.cmake').read_text()
    src = cached_source(ROOT / 'build/app') / 'src'
    expected = re.search(r'set\(EDI_GUI_COMPONENTS_SRC_SHA256\s+([0-9a-f]{64})\)', cmake)
    assert expected and src.is_dir(), "The configured GUI must carry edi's pinned source tree"
    inventory = ''.join(
        f'{path.relative_to(src).as_posix()} {hashlib.sha256(path.read_bytes()).hexdigest()}\n'
        for path in sorted(src.rglob('*'), key=lambda p: p.relative_to(src).as_posix())
        if path.is_file()
    )
    assert hashlib.sha256(inventory.encode()).hexdigest() == expected[1], (
        'The crop gate must read the current edi pin, never stale or locally edited GUI files'
    )
    return src / 'EasyApplication/Gui'


def sources():
    result = {path.relative_to(ROOT).as_posix(): path.read_text() for path in QML.rglob('*.qml')}
    base = pinned_gui().parent
    assert base.is_dir(), (
        'The census requires the configured app and its selected pinned base QML modules'
    )
    result.update({
        'base/' + path.relative_to(base).as_posix(): path.read_text()
        for path in base.rglob('*.qml')
    })
    return result


def deferred(path):
    return path in DEFERRED['files']


def test_overlap_deferrals_are_explicit():
    assert DEFERRED['heads'].keys() == {'magnetic_structures', 'online_data'}, (
        'The census identifies both overlapping branches and the exact heads it measured'
    )
    assert len(DEFERRED['files']) == len(set(DEFERRED['files'])), (
        'Each file deferred to the final shared-control pass has one named entry'
    )
    for path in DEFERRED['files']:
        assert (ROOT / path).is_file(), (
            'A deferred census path must name an actual QML file: ' + path
        )


def starts_ternary(words, index):
    return (
        words[index] == '?'
        and (index == 0 or words[index - 1] != '?')
        and index + 1 < len(words)
        and words[index + 1] != '?'
        and not words[index + 1].startswith('.')
    )


def binding(body, name):
    depth = 0
    for index, word in enumerate(body[:-1]):
        if depth == 0 and word == name and body[index + 1] == ':':
            result = []
            level = ternaries = 0
            for offset in range(index + 2, len(body)):
                value = body[offset]
                if (
                    level == 0
                    and ternaries == 0
                    and (
                        value in {'property', 'readonly', 'function', 'signal', ';'}
                        or (offset + 1 < len(body) and body[offset + 1] == ':')
                    )
                ):
                    break
                result.append(value)
                if level == 0:
                    ternaries += starts_ternary(body, offset)
                    ternaries -= value == ':' and ternaries > 0
                level += value in {'(', '[', '{'}
                level -= value in {')', ']', '}'}
            return result
        depth += word in {'(', '[', '{'}
        depth -= word in {')', ']', '}'}
    return []


def requires_decision(expression, decision):
    def unwrap(words):
        while words and words[0] == '(' and words[-1] == ')':
            depth = 0
            consumed = 0
            for word in words:
                consumed += 1
                depth += word == '('
                depth -= word == ')'
                if depth == 0:
                    break
            if consumed != len(words):
                break
            words = words[1:-1]
        return words

    expression = unwrap(expression)
    factors = []
    start = depth = 0
    for index, word in enumerate(expression):
        if depth == 0 and expression[index : index + 2] == ['|', '|']:
            return False
        if depth == 0 and expression[index : index + 2] == ['&', '&']:
            factors.append(expression[start:index])
            start = index + 2
        depth += word in {'(', '[', '{'}
        depth -= word in {')', ']', '}'}
    factors.append(expression[start:])
    for part in factors:
        factor = unwrap(part)
        if len(factor) < 3 or factor[:2] != [decision, '('] or factor[-1] != ')':
            continue
        depth = 0
        consumed = 1
        for word in factor[1:]:
            consumed += 1
            depth += word == '('
            depth -= word == ')'
            if depth == 0:
                break
        if consumed == len(factor):
            return True
    return False


def test_census_rejects_visibility_bypasses():
    assert requires_decision(tokens('hovered && Policy.allowed(control)'), 'Policy.allowed'), (
        'A genuine required level decision remains admissible'
    )
    for source in (
        'true || Policy.allowed(control)',
        'hovered || (Policy.allowed(control) && text)',
        'hovered && (true || Policy.allowed(control))',
        'hovered; onClicked: Policy.allowed(control)',
        '"Policy.allowed(control)"',
        'hovered /* Policy.allowed(control) */',
    ):
        body = tokens('visible: ' + source)
        assert not requires_decision(binding(body, 'visible'), 'Policy.allowed'), (
            'A named call must be a required visibility conjunct, not a comment or bypass: '
            + source
        )

    prefix = 'import EasyApplication.Gui.Globals as Policy; '
    for kind, visible, delay in (
        ('ToolTip', 'visible', ''),
        ('WarningToolTip', 'visible', ''),
        ('Button', 'ToolTip.visible', 'ToolTip.delay: Policy.Vars.toolTipDelay;'),
    ):
        call = 'Policy.Vars.toolTipAllowed(false, false)'
        valid = prefix + kind + ' { ' + delay + visible + ': ' + call + ' }'
        assert not tooltip_violations(valid), (
            'Explicit and attached level decisions remain admissible'
        )
        for plant in (
            valid.replace('toolTipAllowed', 'unrelatedHelper'),
            valid.replace('Policy.Vars.toolTipAllowed(false, false)', 'true'),
            valid.replace(call, 'true || ' + call),
        ):
            assert tooltip_violations(plant), (
                'An unrelated helper or bypass cannot become the expected policy'
            )
    assert tooltip_violations(valid.replace('ToolTip.delay: Policy.Vars.toolTipDelay;', '')), (
        'Attached tooltips must use the shared delay as well as the level decision'
    )
    for path, kind, exception in (
        (SHARED_TOOLTIP, 'T.ToolTip', 'reading'),
        (SLIDER, 'EaElements.ToolTip', 'dragged'),
    ):
        mixed = prefix + (
            f'{kind} {{ visible: requested && ({exception} || '
            'Policy.Vars.toolTipAllowed(false, false)); '
            f'delay: {exception} ? 0 : Policy.Vars.toolTipDelay }}'
        )
        assert not tooltip_violations(mixed, path=path), (
            'ADR-0076: chart readings and values being dragged keep their immediate display'
        )
        for changed in (
            mixed.replace(f'{exception} ||', 'true ||'),
            mixed.replace('false, false))', 'false, false) || true)'),
            mixed.replace(f'{exception} ? 0', f'{exception} ? 1000'),
            mixed.replace(
                f'{exception} ? 0 : Policy.Vars.toolTipDelay',
                f'{exception} ? Policy.Vars.toolTipDelay : 0',
            ),
            mixed.replace(exception, 'data'),
        ):
            assert tooltip_violations(changed, path=path), (
                'ADR-0076: hover text must pass the level decision and use the selected delay'
            )
        assert tooltip_violations(mixed, path='app/qml/Caller.qml'), (
            'Only the named renderer or slider may supply its display exception'
        )
    reading = prefix + 'ToolTip { reading: true; requested: hovered }'
    assert all(not tooltip_violations(reading, path=path) for path in CHART_READINGS), (
        'The correlation and reflection charts may request the immediate reading'
    )
    assert tooltip_violations(reading, path='app/qml/Components/SideBarGroup.qml'), (
        'An icon title must follow the level and delay like other hover text'
    )
    guide = prefix + 'ToolTip { delay: 0; requested: pageOpen }'
    assert not tooltip_violations(guide, path=PINNED_GUIDE), (
        'The pinned guide opens with its page and inherits the shared level decision'
    )
    assert tooltip_violations(guide.replace('requested:', 'visible:'), path=PINNED_GUIDE), (
        'The guide cannot use its immediate delay to bypass the level decision'
    )


def tooltip_violations(source, *, path=None):
    # ADR-0076 names the entry point; the level actor checks gate 2's truth table.
    aliases = re.findall(r'import\s+EasyApplication.Gui.Globals\s+as\s+(\w+)', source)
    decisions = {alias + '.Vars.toolTipAllowed' for alias in aliases}
    failures = []
    for kind, body in qml_objects(source):
        explicit = kind.rsplit('.', 1)[-1] in {'ToolTip', 'WarningToolTip'}
        visible = 'visible' if explicit else 'ToolTip.visible'
        delay_name = 'delay' if explicit else 'ToolTip.delay'
        props = dict(properties(body))
        exception = {
            (SHARED_TOOLTIP, 'T.ToolTip'): 'reading',
            (SLIDER, 'EaElements.ToolTip'): 'dragged',
        }.get((path, kind))
        if (
            explicit
            and 'reading' in props
            and exception != 'reading'
            and path not in CHART_READINGS
        ):
            failures.append('only chart readings may request immediate display')
        allowed_delays = [[alias + '.Vars.toolTipDelay'] for alias in aliases]
        if exception:
            allowed_delays.extend(
                [exception, '?', '0', ':', alias + '.Vars.toolTipDelay'] for alias in aliases
            )
        if path == PINNED_GUIDE and explicit and 'requested' in props and visible not in props:
            allowed_delays.append(['0'])
        if delay_name in props and binding(body, delay_name) not in allowed_delays:
            failures.append(delay_name + ' freezes a per-instance delay outside the shared policy')
        if visible not in props:
            continue
        request = binding(body, visible)
        if exception and request[-1:] == [')']:
            exception_branch = ['(', exception, '|', '|']
            for index in range(len(request) - 3):
                if request[index : index + 4] == exception_branch:
                    request = [*request[:index], *request[index + 4 : -1]]
                    break
        if not any(requires_decision(request, name) for name in decisions):
            failures.append(visible + ' bypasses the level decision')
        if not explicit and binding(body, 'ToolTip.delay') not in [
            [alias + '.Vars.toolTipDelay'] for alias in aliases
        ]:
            failures.append('attached tooltip bypasses the shared delay')
    return failures


def test_tooltip_uses_share_one_level_decision():
    failures = []
    found = []
    for path, source in sources().items():
        if deferred(path) and path not in {
            'app/qml/Main.qml',
            'app/qml/Components/AppPreferencesDialog.qml',
            'app/qml/Globals/Preferences.qml',
        }:
            continue
        words = tokens(re.sub(r'property\s+bool\s+showToolTips\s*:\s*(?:true|false)', '', source))
        failures.extend(
            path + ': direct legacy showToolTips read'
            for word in words
            if word.endswith('showToolTips')
        )
        for kind, body in qml_objects(source):
            if kind.rsplit('.', 1)[-1] in {
                'ToolTip',
                'WarningToolTip',
            } or 'ToolTip.visible' in dict(properties(body)):
                found.append(path)
        failures.extend(path + ': ' + problem for problem in tooltip_violations(source, path=path))
    assert found, (
        'The census must reach actual tooltip declarations, including the shared component'
    )
    assert not failures, (
        'Every tooltip use follows one level decision; unit 6 defers '
        + ', '.join(DEFERRED['files'])
        + '; violations: '
        + '; '.join(failures)
    )


def inline_components(source):
    """A file's own `component Name: Base {}` types; each use is a control, not the declaration."""
    words = tokens(source)
    declared = {}
    for index in range(len(words) - 4):
        if words[index] == 'component' and words[index + 2] == ':' and words[index + 4] == '{':
            declared[words[index + 1]] = words[index + 3]
            words[index + 3] = 'InlineDeclaration' + words[index + 1]
    source = ' '.join(words)
    bodies = dict(qml_objects(source))
    return source, {
        name: (base, bodies['InlineDeclaration' + name]) for name, base in declared.items()
    }


def test_every_popup_button_has_an_icon():
    all_sources = sources()
    roots = {}
    for path, source in all_sources.items():
        objects = list(qml_objects(source))
        if objects:
            roots[Path(path).stem] = objects[-1]

    def inherits(kind, targets, known, seen=()):
        short = kind.rsplit('.', 1)[-1]
        if short in targets:
            return True
        if short in known and short not in seen:
            return inherits(known[short][0], targets, known, (*seen, short))
        return False

    def icon(kind, body, known, seen=()):
        props = dict(properties(body))
        if any(
            key in props and props[key] not in {'""', "''"}
            for key in ('fontIcon', 'icon.source', 'icon.name')
        ):
            return True
        # A menu row of tags draws its icon in the chip.
        chips = [chip for name, chip in qml_objects(' '.join(body)) if name == 'TagChip']
        if any('icon' in dict(properties(chip)) for chip in chips):
            return True
        short = kind.rsplit('.', 1)[-1]
        return short in known and short not in seen and icon(*known[short], known, (*seen, short))

    failures = []
    count = 0
    for path, source in all_sources.items():
        if deferred(path):
            continue
        rewritten, inline = inline_components(source)
        known = roots | inline
        for kind, body in qml_objects(rewritten):
            if not inherits(kind, {'Popup', 'Dialog', 'Menu', 'AppDialog'}, known):
                continue
            # Reparse the complete popup body so nested layout containers cannot
            # hide a button. Strings and comments remain lexical tokens.
            for button, contents in qml_objects(' '.join(body)):
                if inherits(button, {'DialogButtonBox'}, known):
                    continue
                if not inherits(button, {'Button', 'ToolButton', 'MenuItem'}, known):
                    continue
                count += 1
                if not icon(button, contents, known):
                    label = dict(properties(contents)).get(
                        'objectName', dict(properties(contents)).get('text', button)
                    )
                    failures.append(f'{path}: {button} {label}')
    assert count, 'The popup census must visit actual nested popup buttons'
    assert not failures, (
        'Every popup button has an icon; no unnamed exceptions; unit 6 defers '
        + ', '.join(DEFERRED['files'])
        + '; violations: '
        + '; '.join(sorted(set(failures)))
    )


def test_popup_census_reads_each_use_of_an_inline_component(monkeypatch):
    menu = 'Menu { component Line: MenuItem { property int index } Line { %s text: "One" } }'
    base = {'base/MenuItem.qml': 'import QtQuick.Templates as T; T.MenuItem {}'}
    monkeypatch.setattr(
        __name__ + '.sources', lambda: base | {'app/Lines.qml': menu % 'fontIcon: "plus";'}
    )
    test_every_popup_button_has_an_icon()
    monkeypatch.setattr(__name__ + '.sources', lambda: base | {'app/Lines.qml': menu % ''})
    with pytest.raises(AssertionError, match='Every popup button has an icon'):
        test_every_popup_button_has_an_icon()


def test_tooltip_choices_flush_browser_storage():
    source = (QML / 'Globals/Preferences.qml').read_text()
    words = tokens(source)
    for handler in ('onToolTipLevelChanged', 'onToolTipDelayChanged'):
        start = words.index(handler)
        body = binding(words[start:], handler)
        sync = ['settings.sync', '(', ')', ';']
        flush = ['ApplicationInfo.storeSettings', '(', ')']
        sync_at = next((i for i in range(len(body)) if body[i : i + len(sync)] == sync), -1)
        after_sync = body[sync_at + len(sync) : sync_at + len(sync) + len(flush)]
        assert sync_at >= 0 and after_sync == flush, (
            'Every tooltip choice syncs its file then immediately stores browser settings: '
            + handler
        )


def test_popup_census_preserves_custom_footer_buttons(monkeypatch):
    inventory = {
        'base/Button.qml': 'import QtQuick.Templates as T; T.Button {}',
        'base/DialogButtonBox.qml': 'import QtQuick.Templates as T; T.DialogButtonBox {}',
        'app/Dialog.qml': (
            'Dialog { DialogButtonBox { standardButtons: DialogButtonBox.Ok } '
            'Button { text: "Custom"; fontIcon: "plus" } }'
        ),
    }
    monkeypatch.setattr(__name__ + '.sources', lambda: inventory)
    test_every_popup_button_has_an_icon()
    for body in (
        (
            'Dialog { DialogButtonBox { Button { text: "Nested custom" } } '
            'Button { text: "Custom"; fontIcon: "plus" } }'
        ),
        (
            'Dialog { DialogButtonBox { standardButtons: DialogButtonBox.Ok } '
            'Button { text: "Custom" } }'
        ),
    ):
        inventory['app/Dialog.qml'] = body
        with pytest.raises(AssertionError, match='Every popup button has an icon'):
            test_every_popup_button_has_an_icon()


@pytest.mark.parametrize(
    ('kind', 'visible', 'delay'),
    [
        ('ToolTip', 'requested', 'delay'),
        ('WarningToolTip', 'requested', 'delay'),
        ('Button', 'ToolTip.text', 'ToolTip.delay'),
    ],
)
def test_tooltip_delay_census_rejects_instance_overrides(kind, visible, delay):
    prefix = 'import EasyApplication.Gui.Globals as Policy; '
    source = prefix + kind + ' { ' + visible + ': true; ' + delay + ': Policy.Vars.toolTipDelay; }'
    assert not tooltip_violations(source), (
        'ADR-0076: an explicit delay remains bound to the one live shared setting'
    )
    for frozen in [
        '1000',
        '1500',
        'savedDelay',
        'Policy.Vars.toolTipDelay + 1',
        'true ? 1000 : Policy.Vars.toolTipDelay',
    ]:
        assert tooltip_violations(source.replace('Policy.Vars.toolTipDelay;', frozen + ';')), (
            'ADR-0076: explicit and attached tooltips cannot freeze or bypass the live delay'
        )
