"""build, surface and regression-image boundaries.

The screenshot checks are labelled regression pins; they do not certify the look.
The source checker closes the explicitly forbidden dictionary/JSON API seam and
carries adversarial inputs. Behavioral correctness is in tests/unit/app.
"""

from __future__ import annotations

import copy
import hashlib
import json
import re
import shlex
import struct
import tomllib
from pathlib import Path

import pytest
import yaml

from tests.fixtures import experiment_blocks
from tests.fixtures.e04_t1.project_actor import ORACLE, REGISTRY, is_verification
from tests.fixtures.e04_t1.wish_start_inputs import previous_wish_start
from tests.fixtures.e09_t75_workflow import active, ci_route, load_workflow
from tests.fixtures.example_catalogue.current_selection import (
    CERIA_ROUND_ROBIN,
    CERIA_ROUND_ROBIN_SAMPLE,
)
from tests.fixtures.metadata_transition import d20_background, example_starts, schema_six_inputs
from tests.fixtures.metadata_transition.source_bytes import (
    previous_example_description,
    read_previous,
)
from tests.fixtures.online_links.hdf5 import archive_members
from tests.fixtures.stop_defaults import example_inputs
from tests.integration.py.ci_runner_contract import self_hosted_runners

# The published replacement also reports every spin-box indicator edit to Preferences.
# Digests are frozen from its archive's root src inventory; ADR-0015.

GUI_PIN = 'e7e096ff8c6e4ed7395af1d7e937f211bb582ae4'
GUI_ARCHIVE_SHA256 = 'd4526fe439f76f6ed792d128e522761ceec3e126b073cb9d755740c173d1038e'
GUI_SOURCE_SHA256 = '40b9fa747514b868687c95cf6e169a8e1cf303317cb677a32862de1398ba44b7'

ROOT = Path(__file__).resolve().parents[3]
SCREENSHOTS = ROOT / 'docs/dev/design/app-screenshots'
FORBIDDEN = {
    'QVariant',
    'QVariantMap',
    'QVariantHash',
    'QVariantList',
    'QJsonObject',
    'QJsonArray',
    'QJsonDocument',
    'QJsonValue',
}


def without_comments(source):
    return re.sub(r'//[^\n]*|/\*.*?\*/', '', source, flags=re.DOTALL)


def owned_property_spans(source, relative_path, header, owner, declaration, *, invokable=False):  # noqa: PLR0911 - each failed identity check refuses independently
    # Except only the one declared property of its qualified owner and header.
    if relative_path != header:
        return set()
    classes = []
    for match in re.finditer(r'\b(?:class|struct)\s+(\w+)[^;{}]*\{', source):
        depth, end = 1, match.end()
        while end < len(source) and depth:
            depth += (source[end] == '{') - (source[end] == '}')
            end += 1
        if depth:
            return set()
        classes.append((match[1], match.end(), end))
    if sum(name == owner for name, _, _ in classes) != 1:
        return set()
    namespaces = []
    for match in re.finditer(r'\bnamespace\s*(\w+(?:::\w+)*)?\s*\{', source):
        depth, end = 1, match.end()
        while end < len(source) and depth:
            depth += (source[end] == '{') - (source[end] == '}')
            end += 1
        if depth:
            return set()
        namespaces.append((match[1], match.end(), end))
    properties = list(
        re.finditer(
            r'Q_INVOKABLE\s+([^;{]+)' if invokable else r'Q_PROPERTY\s*\((.*?)\)',
            source,
            re.DOTALL,
        )
    )
    named = [m for m in properties if re.fullmatch(declaration, m[1])]
    if len(named) != 1:
        return set()
    prop = named[0]
    enclosing = [name for name, start, end in namespaces if start <= prop.start() < end]
    if enclosing != ['edi_app']:
        return set()
    owners = [entry for entry in classes if entry[1] <= prop.start() < entry[2]]
    if not owners or min(owners, key=lambda entry: entry[2] - entry[1])[0] != owner:
        return set()
    return {prop.span()}


def report_model_exception_spans(source, relative_path):
    # The legacy report map remains until its typed schema successor.
    return owned_property_spans(
        source,
        relative_path,
        'app/src/report_view_model.hpp',
        'ReportViewModel',
        r'\s*QVariantMap\s+model\s+READ\s+model\s+NOTIFY\s+modelChanged\s*',
    )


def structure_bonds_exception_spans(source, relative_path):
    return owned_property_spans(
        source,
        relative_path,
        'app/src/structure_view_model.hpp',
        'StructureViewModel',
        r'\s*QVariantList\s+bonds\s+READ\s+bonds\s+NOTIFY\s+bondsChanged\s*',
    )


def shipped_method_exception_spans(source, relative_path):
    # Labelled API regression pins from the shipped toolbar and comparison-plot owners.
    rows = [
        (
            'app/src/toolbar_row.hpp',
            'ToolbarRow',
            (
                r'\s*QVariantMap\s+layout\s*\(\s*const\s+QVariantList\s*&\s*units,\s*double\s+left,'
                r'\s*double\s+right,\s*double\s+spacing,\s*double\s+groupSpacing,'
                r'\s*double\s+moreWidth\s*\)\s*const\s*'
            ),
        ),
        (
            'app/src/experiment_view_model.hpp',
            'ExperimentViewModel',
            r'\s*QVariantMap\s+measCalcPoints\s*\(\s*int\s+scale\s*=\s*0\s*\)\s*const\s*',
        ),
    ]
    return set().union(
        *(
            owned_property_spans(source, relative_path, header, owner, declaration, invokable=True)
            for header, owner, declaration in rows
        )
    )


def assistant_exception_spans(source, relative_path):
    # ADR-0015: free-form reports, activity payload and usage remain maps.
    if relative_path != 'app/src/assistant_view_model.hpp':
        return set()
    patterns = [
        r'Q_PROPERTY\s*\(\s*QVariantMap\s+workReportReceipt\s+READ\s+workReportReceipt\s+NOTIFY\s+workReportReceiptChanged\s*\)',
        r'Q_PROPERTY\s*\(\s*QVariantMap\s+usage\s+READ\s+usage\s+NOTIFY\s+usageChanged\s*\)',
        r'void\s+workReportFinished\s*\(\s*QVariantMap\s+receipt\s*\)\s*;',
        r'Q_INVOKABLE\s+QVariantMap\s+captureWorkReport\s*\(\s*\)\s*;',
        (
            r'Q_INVOKABLE\s+QVariantMap\s+activityHumanDetails\s*\('
            r'\s*const QString&\s+rowId,\s*const QString&\s+kind,'
            r'\s*const QString&\s+status\s*\)\s*const\s*;'
        ),
    ]
    allowed = set()
    for pattern in patterns:
        matches = list(re.finditer(pattern, source))
        if len(matches) != 1:
            continue
        match = matches[0]
        witness = (
            source[: match.start()]
            + 'Q_PROPERTY(QVariantMap model READ model NOTIFY modelChanged)'
            + source[match.end() :]
        ).replace('AssistantViewModel', 'ReportViewModel')
        if report_model_exception_spans(witness, 'app/src/report_view_model.hpp'):
            allowed.add(match.span())
    return allowed


def api_violations(source, relative_path=None):
    source = without_comments(source)
    forbidden = set(FORBIDDEN)
    aliases = re.findall(r'using\s+(\w+)\s*=\s*([^;]+);|typedef\s+([^;]+)\s+(\w+)\s*;', source)
    for _ in range(len(aliases) + 1):
        for name, value, old_value, old_name in aliases:
            if set(re.findall(r'\w+', value or old_value)) & forbidden:
                forbidden.add(name or old_name)
    allowed = report_model_exception_spans(source, relative_path)
    allowed |= assistant_exception_spans(source, relative_path)
    allowed |= structure_bonds_exception_spans(source, relative_path)
    allowed |= shipped_method_exception_spans(source, relative_path)
    for start, end in sorted(allowed, reverse=True):
        source = source[:start] + ' ' * (end - start) + source[end:]
    surfaces = re.finditer(r'Q_PROPERTY\s*\((.*?)\)|Q_INVOKABLE\s+([^;{]+)', source, re.DOTALL)
    fragments = [
        ' '.join(part or '' for part in match.groups())
        for match in surfaces
        if match.span() not in allowed
    ]
    fragments += re.findall(
        r'(?:Q_SIGNALS|signals|(?:public|protected|private)\s+(?:Q_SLOTS|slots))\s*:(.*?)(?=\n\s*(?:public|private|protected|signals|Q_SIGNALS)\s*:|\Z)',
        source,
        re.DOTALL,
    )
    return [part for part in fragments if set(re.findall(r'\w+', part)) & forbidden]


@pytest.mark.parametrize(
    'declaration',
    [
        'Q_PROPERTY(QVariantMap state READ state NOTIFY changed)',
        'Q_INVOKABLE QJsonObject snapshot() const;',
        'signals:\n void changed(QVariant state);\nprivate:\n int x;',
        'public slots:\n void replace(QJsonDocument state);',
        'using Payload = QVariantHash; using State = Payload; Q_PROPERTY(State state READ state)',
        'typedef QVariantList Payload; Q_INVOKABLE void replace(Payload p);',
    ],
)
def test_typed_api_escape_rehearsals(declaration):
    assert api_violations(declaration), (
        'I2: dictionary/JSON properties, methods, signals, slots and aliases must be rejected'
    )


def test_typed_api_allows_model_internal_variants():
    header = 'app/src/assistant_view_model.hpp'
    for declaration in (
        'Q_PROPERTY(QVariantMap usage READ usage NOTIFY usageChanged)',
        (
            'Q_PROPERTY(QVariantMap workReportReceipt READ workReportReceipt '
            'NOTIFY workReportReceiptChanged)'
        ),
        'Q_INVOKABLE QVariantMap captureWorkReport();',
        'signals: void workReportFinished(QVariantMap receipt);',
        (
            'Q_INVOKABLE QVariantMap activityHumanDetails(const QString& rowId, '
            'const QString& kind, const QString& status) const;'
        ),
    ):
        source = 'namespace edi_app { class AssistantViewModel { ' + declaration + ' }; }'
        assert not api_violations(source, header), (
            'I2 ADR-0015 admits only the exact named free-form surface'
        )
        for escaped, path in (
            (source, 'app/src/foreign.hpp'),
            (source.replace('AssistantViewModel', 'OtherViewModel'), header),
            (source.replace('namespace edi_app', 'namespace foreign'), header),
            (source.replace(declaration, declaration + declaration), header),
        ):
            assert api_violations(escaped, path), (
                'I2 ADR-0015 exceptions cannot escape their unique owner and declaration'
            )
    for member in (
        'pendingPlan',
        'pendingQuestion',
        'account',
        'submitDraftAdmission',
        'beginManualControlInput',
    ):
        source = (
            'namespace edi_app { class AssistantViewModel { Q_INVOKABLE QVariantMap '
            + member
            + '(); }; }'
        )
        assert api_violations(source, header), (
            'I2 fixed-shape assistant members remain typed without map exceptions'
        )
    assert not api_violations(
        'QVariant data(const QModelIndex&, int); Q_PROPERTY(double value READ value)'
    ), 'I2: Qt model data() may return QVariant internally while its QML API stays typed'


def test_shipped_view_model_api_is_typed():
    files = list((ROOT / 'app/src').rglob('*.hpp')) + list((ROOT / 'app/src').rglob('*.h'))
    assert files, 'gate 4: the app must declare the typed QObject view-model contract'
    for file in files:
        source = file.read_text()
        if not re.search(
            r'\bQML_(?:ELEMENT|NAMED_ELEMENT|ANONYMOUS|SINGLETON|VALUE_TYPE)\b',
            without_comments(source),
        ):
            continue  # Private provider transport signals do not cross the QML API.
        assert not api_violations(source, file.relative_to(ROOT).as_posix()), (
            'I2: fixed-shape APIs must be typed; only the named ADR-0015 report, activity '
            f'and usage maps are allowed in {file.relative_to(ROOT)}'
        )
    for file in (ROOT / 'app/qml').rglob('*.qml'):
        qml = without_comments(file.read_text())
        if file.relative_to(ROOT).as_posix() == 'app/qml/Components/TutorialPanel.qml':
            # The geometry snapshot is one-way demo telemetry. It never
            # carries scientific view-model state or feeds back into the app.
            telemetry = (
                'panel.inspectedControls = JSON.stringify(protectedRects.map(entry => '
                '[entry.name, entry.rect.x, entry.rect.y, entry.rect.width, entry.rect.height]));'
            )
            assert qml.count(telemetry) == 1, 'Only the protected rectangles are serialized'
            qml = qml.replace(telemetry, '', 1)
        if file.relative_to(ROOT).as_posix() == 'app/qml/Components/DataTable.qml':
            # Two maps of row heights are compared as text; nothing is read back from it.
            comparison = 'if (JSON.stringify(extras) !== JSON.stringify(rowExtras))'
            assert qml.count(comparison) == 1, 'Only the extra row heights are compared as text'
            qml = qml.replace(comparison, '', 1)
        assert not re.search(r'JSON\s*\.\s*(?:parse|stringify)\s*\(|\bJsonListModel\b', qml), (
            f'I2: no dictionary round trips or JsonListModel in {file.relative_to(ROOT)}'
        )


REPORT_EXCEPTION = (
    'namespace edi_app { class ReportViewModel : public QObject { '
    'Q_PROPERTY(QVariantMap model READ model NOTIFY modelChanged) }; }'
)
REPORT_HEADER = 'app/src/report_view_model.hpp'


def test_structure_bonds_legacy_container_is_scoped_to_its_declared_owner():
    source = (
        'namespace edi_app { class StructureViewModel : public QObject { '
        'Q_PROPERTY(QVariantList bonds READ bonds NOTIFY bondsChanged) }; }'
    )
    header = 'app/src/structure_view_model.hpp'
    assert not api_violations(source, header), (
        'The shipped structure bond list is the one named legacy container for this owner'
    )
    for changed, path in [
        (source, 'app/src/other.hpp'),
        (source.replace('namespace edi_app', 'namespace other'), header),
        (source.replace('class StructureViewModel', 'class Other'), header),
        (source.replace('bonds READ bonds', 'other READ other'), header),
        (source.replace('QVariantList', 'QVariantMap'), header),
        (source.replace('};', 'Q_PROPERTY(QVariantList extra READ extra) };'), header),
    ]:
        assert api_violations(changed, path), (
            'The legacy bond-list exception cannot admit another owner, member, type or API'
        )


def test_shipped_container_methods_cannot_admit_another_untyped_surface():
    rows = [
        (
            'app/src/toolbar_row.hpp',
            'ToolbarRow',
            (
                'QVariantMap layout(const QVariantList& units, '
                'double left, double right, double spacing, '
                'double groupSpacing, double moreWidth) const'
            ),
        ),
        (
            'app/src/experiment_view_model.hpp',
            'ExperimentViewModel',
            'QVariantMap measCalcPoints(int scale = 0) const',
        ),
    ]
    for path, owner, declaration in rows:
        source = (
            'namespace edi_app { '
            f'class {owner} : public QObject {{ Q_INVOKABLE {declaration}; }}; }}'
        )
        assert not api_violations(source, path), (
            'Only the named shipped container method of its qualified owner is retained'
        )
        for changed, header in [
            (source, 'app/src/other.hpp'),
            (source.replace(owner, 'Other'), path),
            (source.replace('QVariantMap', 'QVariantHash'), path),
            (source.replace('};', 'Q_PROPERTY(QVariantMap extra READ extra) };'), path),
        ]:
            assert api_violations(changed, header), (
                'Shipped legacy method pins do not permit another owner, type, member or API'
            )


def test_report_model_owner_exception_is_exactly_one_named_property():
    assert not api_violations(REPORT_EXCEPTION, REPORT_HEADER), (
        'I2 owner decision 3f2ce1cf6 admits only ReportViewModel.model QVariantMap; '
        'the planned schema successor removes the exception'
    )


@pytest.mark.parametrize(
    'escape',
    [
        'anonymous-namespace',
        'foreign-namespace',
        'nested-namespace',
        'second',
        'renamed',
        'other-class',
        'other-file',
        'duplicate',
        'list',
        'hash',
        'json',
        'alias',
        'nested',
        'method',
        'signal',
        'savedReports',
        'figures',
        'suText',
        'setPoints',
    ],
)
def test_report_model_owner_exception_cannot_widen(escape):
    source, path = REPORT_EXCEPTION, REPORT_HEADER
    if escape == 'anonymous-namespace':
        source = source.replace('namespace edi_app {', 'namespace edi_app { namespace {') + '}'
    elif escape == 'foreign-namespace':
        source = source.replace('namespace edi_app', 'namespace other')
    elif escape == 'nested-namespace':
        source = (
            source.replace('namespace edi_app {', 'namespace edi_app { namespace other {') + '}'
        )
    elif escape == 'second':
        source = source.replace('};', 'Q_PROPERTY(QVariantMap second READ second) };')
    elif escape == 'renamed':
        source = source.replace('QVariantMap model', 'QVariantMap payload')
    elif escape == 'other-class':
        source = source.replace('ReportViewModel', 'OtherViewModel')
    elif escape == 'other-file':
        path = 'app/src/other.hpp'
    elif escape == 'duplicate':
        source += REPORT_EXCEPTION
    elif escape in {'list', 'hash', 'json'}:
        source = source.replace(
            'QVariantMap',
            {'list': 'QVariantList', 'hash': 'QVariantHash', 'json': 'QJsonObject'}[escape],
        )
    elif escape == 'alias':
        source = 'using Payload = QVariantMap;' + source.replace(
            'QVariantMap model', 'Payload model'
        )
    elif escape == 'nested':
        source = source.replace('Q_PROPERTY', 'class OtherViewModel { Q_PROPERTY').replace(
            ' };', ' }; };'
        )
    else:
        added = {
            'method': 'Q_INVOKABLE QVariantMap payload();',
            'signal': 'signals:\n void changed(QVariantList values);',
            'savedReports': 'Q_PROPERTY(QVariantList savedReports READ savedReports)',
            'figures': 'Q_INVOKABLE void saveReport(QVariantMap figures);',
            'suText': 'Q_PROPERTY(QVariantMap suText READ suText)',
            'setPoints': 'Q_INVOKABLE void setPoints(QVariantList points);',
        }[escape]
        source = source.replace('};', added + ' };')
    assert api_violations(source, path), (
        'I2: the single temporary model exception refuses second/renamed/foreign '
        f'properties and every other dictionary, list or JSON crossing; escape={escape}'
    )


def assert_gui_pin(source):
    source = re.sub(r'#[^\n]*', '', source)
    for name, value in (
        ('SHA', GUI_PIN),
        ('ARCHIVE_SHA256', GUI_ARCHIVE_SHA256),
        ('SRC_SHA256', GUI_SOURCE_SHA256),
    ):
        values = re.findall(
            r'set\s*\(\s*EDI_GUI_COMPONENTS_' + name + r'\s+([^\s)]+)\s*\)', source
        )
        assert values == [value], (
            'The selected upstream GUI commit and both independently frozen digests must be exact'
        )


def test_shipped_qml_imports_and_base_pin():
    # Before: LGPL modules only. 's GPL app decision and 's
    # accepted plan admit QtGraphs and QtQuick3D; the other exclusions stay.
    forbidden = r'QtWebEngine|QtWebView|QtCharts|Qt5Compat|QtTest|QtMultimedia'
    files = list((ROOT / 'app/qml').rglob('*.qml'))
    assert files, 'gate 2: the product QML tree is nonempty'
    for file in files:
        assert not re.search(
            r'^\s*import\s+(?:' + forbidden + r')\b', file.read_text(), re.MULTILINE
        ), f'I13 /: only base modules and GPL QtGraphs/QtQuick3D ship: {file}'
    cmake = ROOT / 'cmake/EdiGuiBase.cmake'
    assert cmake.is_file(), (
        'I11: gui-components must be acquired through the checked pinned base adapter'
    )
    assert_gui_pin(cmake.read_text())
    host = (ROOT / 'app/main.cpp').read_text()
    assert 'QTest::' not in host, 'I16: the shipped demo uses real events without linking QtTest'


@pytest.mark.parametrize('damage', ['commit', 'archive', 'source', 'comment', 'duplicate'])
def test_gui_pin_rejects_identity_digest_and_declaration_escapes(damage):
    source = (ROOT / 'cmake/EdiGuiBase.cmake').read_text()
    assert_gui_pin(source)
    selected = {
        'commit': GUI_PIN,
        'archive': GUI_ARCHIVE_SHA256,
        'source': GUI_SOURCE_SHA256,
    }
    if damage in selected:
        source = source.replace(selected[damage], '0' * len(selected[damage]))
    elif damage == 'comment':
        source = re.sub(
            r'(?m)^set\(EDI_GUI_COMPONENTS_SHA ', '# set(EDI_GUI_COMPONENTS_SHA ', source
        )
    else:
        source += f'\nset(EDI_GUI_COMPONENTS_SHA {GUI_PIN})\n'
    with pytest.raises(AssertionError, match='upstream GUI commit'):
        assert_gui_pin(source)


def dependency_commands(manifest, name, seen=None):
    seen = set() if seen is None else seen
    if name in seen:
        return {}
    seen.add(name)
    tasks = dict(manifest.get('tasks', {}))
    for feature in manifest.get('feature', {}).values():
        tasks.update(feature.get('tasks', {}))
    task = tasks.get(name, {})
    if isinstance(task, str):
        return {name: task}
    cmd = task.get('cmd', '')
    commands = {name: shlex.join(cmd) if isinstance(cmd, list) else cmd}
    for dep in task.get('depends-on', []):
        commands.update(
            dependency_commands(manifest, dep if isinstance(dep, str) else dep['task'], seen)
        )
    return commands


def assert_local_app_checks(manifest):
    for task in ('verify-quick', 'verify-full'):
        commands = dependency_commands(manifest, task)
        for disabled in ('app-test', 'app-ui-test'):
            assert disabled not in commands, (
                f' owner decisions 2026-10-02: {task} must not reach disabled {disabled}'
            )
        for script in ('app-lint', 'app-format-check', 'group-app'):
            assert script in commands, f'gate 6/7: {task} must actually reach {script}'
            if script == 'group-app':
                assert shlex.split(commands[script]) == [
                    'pixi',
                    'run',
                    '-e',
                    'app',
                    '--skip-deps',
                    'python',
                    '-m',
                    'pytest',
                    'tests/integration/app',
                    'tests/system/app',
                    '-q',
                ], 'gate 6/7: group-app must execute both app tiers in the locked app environment'
            else:
                assert f'tools/ci/{script}.sh' in commands[script], (
                    f'gate 6/7: reachable {script} must execute its native app checker'
                )

    for task in ('app-verify', 'app-gates'):
        commands = dependency_commands(manifest, task)
        assert not {'app-test', 'app-ui-test'} & commands.keys(), (
            ' owner decisions: both local app gate aggregators omit both disabled tiers'
        )
    for task in ('app-test', 'app-ui-test', 'app-ui-bless'):
        assert f'tools/ci/{task}.sh' in dependency_commands(manifest, task)[task], (
            ' owner decisions: disabled app tiers and image bless remain runnable by hand'
        )


NIGHTLY_APP_CONDITION = (
    "${{ runner.os != 'Windows' && (!cancelled() && (needs.changes.outputs.mode == 'full') "
    "&& steps.apphost.outcome == 'success') }}"
)
QT_SHARD_CONDITION = (
    "${{ steps.shard.outputs.app_tiers == 'true' && env.CI_CADENCE != 'pr' && ("
    + NIGHTLY_APP_CONDITION.removeprefix('${{ ').removesuffix(' }}')
    + ') }}'
)
APP_EVENTS = ('pull_request', 'push', 'schedule', 'workflow_dispatch')
CADENCE_ROUTES = {
    'main-push': ('push', '', 'refs/heads/main', {}, False),
    'scheduled-dev': ('workflow_dispatch', '', 'refs/heads/dev', {'inputs.scheduled': True}, True),
    'manual-dev': ('workflow_dispatch', '', 'refs/heads/dev', {}, True),
    'release-pr': ('pull_request', 'main', None, {}, False),
    'release-dispatch': (
        'workflow_dispatch',
        '',
        'refs/heads/dev',
        {'inputs.release': True},
        True,
    ),
    'task-pr': ('pull_request', 'dev', None, {}, False),
    'dev-push': ('push', '', 'refs/heads/dev', {}, False),
}


def cadence_route(jobs, name, *, groups=None):
    event, base, ref, inputs, full = CADENCE_ROUTES[name]
    return event, ci_route(jobs, event, base, ref=ref, bindings=inputs | (groups or {})), full


def producer_runs(jobs, name, event, route):
    sdk = 'crysta-sdk'
    states = {}
    if sdk in jobs:
        states[sdk] = 'success' if active(jobs[sdk], event, **route) else 'skipped'
    return active(jobs[name], event, states=states, **route)


APP_OUTPUTS = {
    ('inputs', 'run'): 'true',
    ('apphost', 'outcome'): 'success',
    ('onboarding', 'outcome'): 'success',
}
APP_JOB_PLATFORMS = {'build-linux': 'Linux', 'build-macos': 'macOS', 'build-windows': 'Windows'}
APP_GROUP_TITLE = "The app group's Python tests (tests/integration/app)"
APP_TIER_STEPS = (
    ("The app's Qt Quick Test tier", 'app-test'),
    ('The UI test against the one committed image set', 'app-ui-test'),
)
APP_IMAGE_UPLOAD_TITLE = "Upload the UI test's images and similarity maps"

WINDOWS_APP_TITLE = 'build · Windows'
WINDOWS_BUILD_TITLE = 'Build the app with MSVC, warnings as errors'
WINDOWS_BUILD_COMMAND = (
    'pixi run --manifest-path tools/installer/pixi.toml python '
    'tools/ci/app-windows-build.py --crysta-source .crysta --work build/app-windows '
    '--artifact build/edi-windows-app-artifact'
)
WINDOWS_PACK_COMMAND = (
    'pixi run --manifest-path tools/installer/pixi.toml python '
    'tools/ci/windows_app_artifact.py --pack --artifact build/edi-windows-app-artifact '
    '--work build/app-windows'
)


def assert_windows_app_build(job):
    assert job.get('name') == WINDOWS_APP_TITLE, (
        'gate 7: Windows app work belongs to the single Windows job'
    )
    assert [runner[1] for runner in self_hosted_runners(job)] == ['Windows'], (
        'gate 7: the app builder executes exactly once on Windows'
    )
    steps = job.get('steps', [])
    builds = [step for step in steps if step.get('name') == WINDOWS_BUILD_TITLE]
    assert len(builds) == 1, 'gate 7: Windows has exactly one MSVC warnings-as-errors app build'
    build = builds[0]
    assert build.get('env', {}).get('REUSED') == (
        "${{ steps.previous-app-verify.outcome == 'success' }}"
    ), 'gate 7: Windows repacks only a verified earlier app artifact'
    commands = build.get('run', '').replace('\\\n', '').strip().splitlines()
    assert [shlex.split(command) for command in commands] == [
        shlex.split('if [ "$REUSED" = true ]; then'),
        shlex.split(WINDOWS_PACK_COMMAND),
        ['else'],
        shlex.split(WINDOWS_BUILD_COMMAND),
        ['fi'],
    ], (
        'gate 7: Windows executes the declared MSVC app build on a cold path '
        'and repacks the verified executables on reuse'
    )
    forbidden = {APP_GROUP_TITLE, APP_IMAGE_UPLOAD_TITLE, *(title for title, _ in APP_TIER_STEPS)}
    for event in APP_EVENTS:
        for outcome in ('success', 'failure', 'skipped', 'cancelled'):
            assert active(builds[0], event, outputs={('app-source', 'outcome'): outcome}) == (
                outcome == 'success'
            ), 'gate 7: the Windows MSVC build needs its own successful source export'
        assert not active(
            builds[0], event, outputs={('app-source', 'outcome'): 'success'}, cancelled=True
        ), 'gate 7: cancellation stops the MSVC build'
        assert not any(
            active(step, event, outputs=APP_OUTPUTS, bindings={'runner.os': 'Windows'})
            for step in steps
            if step.get('name') in forbidden
        ), 'gate 7: Windows remains build-only on every event'


def assert_nightly_app_steps(job):
    sharded = any(step.get('id') == 'shard' for step in job['steps'])
    condition = (
        "${{ steps.shard.outputs.app_nightly == 'true' && ("
        + NIGHTLY_APP_CONDITION.removeprefix('${{ ').removesuffix(' }}')
        + ') }}'
        if sharded
        else NIGHTLY_APP_CONDITION
    )
    for title, task in APP_TIER_STEPS:
        steps = [step for step in job['steps'] if step.get('name') == title]
        assert len(steps) == 1, (
            f'owner decision: each nightly app tier is present once; title={title!r}, '
            f'actual count={len(steps)}'
        )
        expected = QT_SHARD_CONDITION if task == 'app-test' and sharded else condition
        assert steps[0].get('if') == expected, (
            'owner decision: app tiers run on the full cadence, including '
            f'after earlier failures; title={title!r}, actual if={steps[0].get("if")!r}'
        )
        assert steps[0].get('run') == f'pixi run -e app --skip-deps {task}', (
            f'owner decision: retain the app tier command; title={title!r}, '
            f'actual run={steps[0].get("run")!r}'
        )
    uploads = [step for step in job['steps'] if step.get('name') == APP_IMAGE_UPLOAD_TITLE]
    assert len(uploads) == 1, (
        f'owner decision: the nightly UI image upload is present once; actual count={len(uploads)}'
    )
    assert uploads[0].get('if') == condition, (
        'owner decision: image upload shares the full cadence and cancellation condition; '
        f'actual if={uploads[0].get("if")!r}'
    )
    assert uploads[0].get('uses') == './.github/actions/store' and set(
        uploads[0].get('with', {}).get('path', '').split()
    ) == {'build/app/ui-actual', 'build/app/ui-diff'}, (
        'owner decision: the nightly upload keeps the actual-image and similarity-map inputs; '
        f'actual upload={uploads[0]}'
    )
    options = uploads[0]['with']
    assert options.get('artifact') == 'app-ui-${{ env.APP_PLATFORM }}' and (
        str(options.get('retention-days')) == '7'
        and options.get('if-no-files-found') == 'ignore'
        and str(options.get('withhold')).lower() == 'true'
    ), 'The diagnostic store keeps the platform and expiry and filters only source text'
    groups = [step for step in job['steps'] if step.get('name') == APP_GROUP_TITLE]
    assert len(groups) == 1 and groups[0].get('run') == 'pixi run --skip-deps group-app', (
        'owner decision: keep the group-app command present once before Qt Quick Test; '
        f'actual group steps={groups}'
    )
    for mode in ('full', 'fast'):
        for platform in APP_JOB_PLATFORMS.values():
            for selected in (False, True) if sharded else (True,):
                assert active(
                    groups[0],
                    'push',
                    outputs=APP_OUTPUTS,
                    bindings={
                        'runner.os': platform,
                        'needs.changes.outputs.mode': mode,
                        'steps.shard.outputs.app_tiers': str(selected).lower(),
                        'steps.shard.outputs.app_nightly': 'false',
                    },
                ) is (selected and platform != 'Windows' and mode == 'full'), (
                    'owner decision: the Python app group follows its own shard and cadence'
                )
    titles = [step.get('name') for step in job['steps']]
    assert titles.index(APP_GROUP_TITLE) < titles.index(APP_TIER_STEPS[0][0]), (
        'owner decision: group-app runs before Qt Quick Test so a Qt Quick failure cannot skip '
        f'the Python app group; actual step order={titles}'
    )


def assert_nightly_app_step_escape_controls():
    # Independent positive policy fixture: these values come from the workflow contract.
    native_condition = (
        "${{ steps.shard.outputs.app_nightly == 'true' && ("
        + NIGHTLY_APP_CONDITION.removeprefix('${{ ').removesuffix(' }}')
        + ') }}'
    )
    job = {
        'steps': [
            {'id': 'shard'},
            {
                'name': APP_GROUP_TITLE,
                'if': (
                    "${{ steps.shard.outputs.app_tiers == 'true' && runner.os != 'Windows' && "
                    "(!cancelled() && (needs.changes.outputs.mode == 'full') "
                    "&& steps.onboarding.outcome == 'success') }}"
                ),
                'run': 'pixi run --skip-deps group-app',
            },
            *[
                {
                    'name': title,
                    'if': QT_SHARD_CONDITION if task == 'app-test' else native_condition,
                    'run': f'pixi run -e app --skip-deps {task}',
                }
                for title, task in APP_TIER_STEPS
            ],
            {
                'name': APP_IMAGE_UPLOAD_TITLE,
                'if': native_condition,
                'uses': './.github/actions/store',
                'with': {
                    'artifact': 'app-ui-${{ env.APP_PLATFORM }}',
                    'path': 'build/app/ui-actual\nbuild/app/ui-diff',
                    'retention-days': 7,
                    'if-no-files-found': 'ignore',
                    'withhold': 'true',
                },
            },
        ]
    }
    assert_nightly_app_steps(job)
    for title in [*(title for title, _ in APP_TIER_STEPS), APP_IMAGE_UPLOAD_TITLE]:
        for condition in (
            None,
            NIGHTLY_APP_CONDITION,
            native_condition.replace('app_nightly', 'app_tiers'),
            False,
            True,
            'false',
            '${{ false }}',
            '${{ always() }}',
            '${{ !cancelled() }}',
            "${{ github.event_name == 'push' }}",
            "${{ github.event_name == 'pull_request' }}",
            native_condition.replace("runner.os != 'Windows' && ", ''),
            native_condition.replace("runner.os != 'Windows'", "runner.os == 'Windows'"),
        ):
            broken = copy.deepcopy(job)
            step = next(step for step in broken['steps'] if step.get('name') == title)
            if condition is None:
                step.pop('if')
            else:
                step['if'] = condition
            with pytest.raises(AssertionError, match='owner decision'):
                assert_nightly_app_steps(broken)
        for duplicate in (False, True):
            broken = copy.deepcopy(job)
            step = next(step for step in broken['steps'] if step.get('name') == title)
            if duplicate:
                broken['steps'].append(copy.deepcopy(step))
            else:
                broken['steps'].remove(step)
            with pytest.raises(AssertionError, match='owner decision'):
                assert_nightly_app_steps(broken)
    group_index = 1
    for condition in (
        None,
        job['steps'][group_index]['if'].replace('app_tiers', 'app_nightly'),
        False,
        True,
        "github.event_name != 'push'",
        "github.event_name != 'schedule'",
        "github.event_name != 'workflow_dispatch'",
        job['steps'][group_index]['if'].replace("runner.os != 'Windows' && ", ''),
    ):
        broken = copy.deepcopy(job)
        if condition is None:
            broken['steps'][group_index].pop('if')
        else:
            broken['steps'][group_index]['if'] = condition
        with pytest.raises(AssertionError, match='owner decision'):
            assert_nightly_app_steps(broken)
    broken = copy.deepcopy(job)
    broken['steps'][group_index], broken['steps'][2] = (
        broken['steps'][2],
        broken['steps'][group_index],
    )
    with pytest.raises(AssertionError, match='before Qt Quick Test'):
        assert_nightly_app_steps(broken)
    for index in (1, 2, 3):
        broken = copy.deepcopy(job)
        broken['steps'][index]['run'] = 'true'
        with pytest.raises(AssertionError, match='owner decision'):
            assert_nightly_app_steps(broken)


@pytest.mark.parametrize('damage', ['missing-edge', 'empty-checker'])
def test_app_reachability_observer_rejects_missing_group_or_checker(damage):
    assert_nightly_app_step_escape_controls()
    manifest = tomllib.loads((ROOT / 'pixi.toml').read_text())
    assert_local_app_checks(manifest)
    for aggregator in ('app-verify', 'app-gates'):
        for task in ('app-test', 'app-ui-test'):
            enabled = copy.deepcopy(manifest)
            spec = (
                enabled['tasks']
                if aggregator == 'app-verify'
                else enabled['feature']['app']['tasks']
            )[aggregator]
            spec['depends-on'].append({'task': task, 'environment': 'app'})
            with pytest.raises(AssertionError, match='owner decision'):
                assert_local_app_checks(enabled)
    broken = copy.deepcopy(manifest)
    if damage == 'missing-edge':
        broken['tasks']['app-verify']['depends-on'].remove('group-app')
    else:
        broken['tasks']['group-app']['cmd'] = 'true'
    with pytest.raises(AssertionError, match='gate 6/7:'):
        assert_local_app_checks(broken)


def test_local_and_ci_gates_reach_app_tests():
    manifest = tomllib.loads((ROOT / 'pixi.toml').read_text())
    assert_local_app_checks(manifest)
    workflow = load_workflow(ROOT / '.github/workflows/ci.yml')
    jobs = {
        name: job
        for name, job in workflow['jobs'].items()
        if name in APP_JOB_PLATFORMS
        or job.get('name') in {f'build · {platform}' for platform in APP_JOB_PLATFORMS.values()}
        or (
            any(step.get('name') == WINDOWS_BUILD_TITLE for step in job.get('steps', []))
            and not name.startswith('test-')
        )
    }
    assert jobs.keys() == APP_JOB_PLATFORMS.keys(), (
        'gate 7: the desktop app has one fixed producer job per platform'
    )
    assert_windows_app_build(jobs['build-windows'])
    for name, platform in APP_JOB_PLATFORMS.items():
        job = jobs[name]
        assert job.get('name') == f'build · {platform}' and 'strategy' not in job, (
            f'gate 7: {platform} has its stable display name without matrix expansion'
        )
        assert [runner[1] for runner in self_hosted_runners(job)] == [platform], (
            f'gate 7: {platform} executes once on its declared OS and architecture'
        )
        for route_name in CADENCE_ROUTES:
            event, route, full = cadence_route(workflow['jobs'], route_name)
            assert producer_runs(workflow['jobs'], name, event, route) is (
                full
                or (
                    platform == 'Linux'
                    and route['bindings']['needs.changes.outputs.mode'] == 'fast'
                )
            ), f'gate 7: {platform} has the expected build on {route_name}'
        if platform == 'Windows':
            continue
        assert not any(
            'tools/ci/app-windows-build.py' in step.get('run', '') for step in job['steps']
        ), 'gate 7: the MSVC build is exclusive to the Windows job'
        shards = workflow['jobs'][name.replace('build-', 'test-')]
        assert name in shards['needs'], 'gate 7: desktop tests wait for their own app build'
        assert_nightly_app_steps(shards)
        shard_bindings = {
            'runner.os': platform,
            'env.APP_PLATFORM': platform,
            'steps.shard.outputs.app_tiers': 'true',
            'steps.shard.outputs.app_nightly': 'true',
            'steps.shard.outputs.qml': 'true',
            'env.CI_CADENCE': 'night',
        }
        build_steps = [step for step in job['steps'] if step.get('id') == 'apphost']
        assert len(build_steps) == 1, f'gate 6/7: {name} has a single app executable producer'
        build = build_steps[0]
        assert build.get('env', {}).get('REUSED') == (
            "${{ steps.previous-app-verify.outcome == 'success' }}"
        ), f'gate 6/7: {name} reuses only a verified earlier app artifact'
        commands = [
            line.strip()
            for line in build.get('run', '').splitlines()
            if line.strip() and not line.lstrip().startswith('#')
        ]
        assert commands[:4] == [
            'if [ "$REUSED" = true ]; then',
            'echo "Using the verified app and test executables from the same commit."',
            'exit 0',
            'fi',
        ], f'gate 6/7: {name} exits on a verified reuse before either build'
        assert commands[4:10] == [
            'if [ "$FAST" = true ]; then',
            (
                'EDI_QML_CACHEGEN=OFF '
                "EDI_APP_TARGETS='edi_app edi_app_tests edi_assistant_ui_tests' "
                'pixi run -e app app-build'
            ),
            'exit 0',
            'fi',
            'app_targets="$(python3 tools/ci/app_test_artifact.py targets)"',
            'EDI_APP_TARGETS="$app_targets" pixi run -e app app-build',
        ], f'gate 6/7: {name} skips QML cache generation only for the scoped fast targets'
        full_titles = {
            APP_GROUP_TITLE,
            APP_IMAGE_UPLOAD_TITLE,
            *(title for title, _ in APP_TIER_STEPS),
        }
        for route_name in CADENCE_ROUTES:
            event, route, full = cadence_route(workflow['jobs'], route_name)
            route['bindings'] |= shard_bindings
            outputs = {**APP_OUTPUTS, ('build', 'outcome'): 'success'}
            assert active(build, event, outputs=outputs, **route), (
                f'gate 6/7: {name} reaches the producer after a successful core build'
            )
            for step in shards['steps']:
                if step.get('name') not in full_titles:
                    continue
                assert (
                    active(
                        step, event, outputs=outputs, states={'earlier-check': 'failure'}, **route
                    )
                    is full
                ), f'gate 7: {step["name"]} runs on full cadence after unrelated failures'
                assert not active(
                    step,
                    event,
                    outputs={
                        **outputs,
                        ('apphost', 'outcome'): 'failure',
                        ('onboarding', 'outcome'): 'skipped',
                    },
                    **route,
                ), f'gate 7: {step["name"]} requires a successful App producer'
                assert not active(step, event, outputs=outputs, cancelled=True, **route), (
                    f'gate 7: cancellation stops {step["name"]}'
                )
            if full:
                for script in ('app-lint', 'app-format-check', 'group-app'):
                    assert any(
                        step.get('run', '').endswith(f' {script}')
                        and active(step, event, outputs=outputs, **route)
                        for step in shards['steps']
                    ), f'gate 6/7: {name} invokes the shared {script} task'
    assert jobs['build-linux']['steps'] == jobs['build-macos']['steps'], (
        'gate 7: Linux and macOS share the same desktop build steps'
    )


def test_originals_remain_byte_identical():
    manifest = yaml.safe_load((SCREENSHOTS / 'originals/provenance.yml').read_text())
    assert manifest['app'] == 'easydiffractionbeta v0.9.9', (
        'gate 5: the owner originals are v0.9.9'
    )
    assert len(manifest['images']) == 16, (
        'gate 5: all selected owner reference states must remain available'
    )
    for row in manifest['images']:
        file = SCREENSHOTS / 'originals' / row['file']
        assert hashlib.sha256(file.read_bytes()).hexdigest() == row['sha256'], (
            f'gate 5: preserve original screenshot bytes: {file.name}'
        )


def assert_numbered_states(names):
    assert sorted(int(name[:2]) for name in names) == list(range(1, 29)), (
        'gate 7: exactly one expected image covers each numbered state 01 through 28'
    )


def assert_image_families(names, example_names, captures, final_captures=()):
    numbered = [name for name in names if re.fullmatch(r'\d{2}-.+\.png', name)]
    assert_numbered_states(numbered)
    task_names = {row['image'] for row in captures if row['image'].startswith('t2-')}
    assert task_names and all(re.fullmatch(r't2-\d{2}-.+\.png', name) for name in task_names), (
        'gate 7/: new captures use the explicitly declared t2 numbered filename family'
    )
    final_names = {row['image'] for row in final_captures if row['image'].startswith('t4-')}
    assert all(re.fullmatch(r't4-\d{2}-.+\.png', name) for name in final_names), (
        'gate 7/: final captures use the explicitly declared t4 numbered filename family'
    )
    expected = example_names | task_names | final_names
    actual = set(names) - set(numbered)
    assert actual == expected, (
        'Example image inventory includes every registered example and every mapped capture; '
        f'missing={sorted(expected - actual)}, unexpected={sorted(actual - expected)}'
    )


def test_one_shared_labelled_regression_baseline_and_pairs():
    # Owner direction 2026-09-27 supersedes the accepted plan's per-OS sets.
    baselines = [
        p
        for p in SCREENSHOTS.iterdir()
        if p.is_dir() and p.name != 'originals' and list(p.glob('*.png'))
    ]
    assert len(baselines) == 1, (
        'gate 7: exactly one committed expected-image set serves every platform'
    )
    baseline = baselines[0]
    assert not any(
        platform in baseline.name.lower() for platform in ('linux', 'macos', 'windows')
    ), 'gate 7: one shared baseline without OS selection'
    provenance = (baseline / 'provenance.yml').read_text()
    assert 'regression pin' in provenance.lower(), (
        'I16: expected images are regression pins, never look-correctness oracles'
    )
    images = sorted(baseline.glob('*.png'))
    # Plan §5b/§15.4 plus owner direction 2026-09-28: include the About capture.
    numbered = [p for p in images if re.fullmatch(r'\d{2}-.+\.png', p.name)]
    assert_numbered_states([p.name for p in numbered])
    assert {
        '09-model-text-mode.png',
        '23-experiment-text.png',
        '24-analysis-text.png',
        '25-report-tof.png',
        '28-home-about.png',
    } <= {p.name for p in numbered}, (
        'gate 7: capture About and the stable TOF report while retaining the monospace Text tabs'
    )
    # New input/UI witnesses do not mint image pins. The retained rename record
    # binds the original three single-crystal screenshot subjects.
    registry = json.loads(
        (ROOT / 'tests/fixtures/example_catalogue/retained-projects.json').read_text()
    )
    example_names = {f'ex-{project["id"]}.png' for project in registry['projects']}
    oracle = json.loads(
        (ROOT / 'tests/fixtures/e04_t1/oracle.js')
        .read_text()
        .split('var frozen = ', 1)[1]
        .removesuffix(';\n')
    )
    registry = set(
        json.loads(
            (ROOT / 'tests/fixtures/example_catalogue/single-crystal-renames.json').read_text()
        )['ids'].values()
    )
    retained_single_crystal = {
        row['id']
        for row in oracle['projects']
        if row['id'] in registry
        and any(
            case['project'] == row['path'] and case.get('singleCrystal')
            for case in oracle['corpus']
        )
        and not is_verification(row)
    }
    assert retained_single_crystal <= {
        row['id']
        for row in yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text())['projects']
    }, 'Image subjects from the existing single-crystal fixtures must remain registered'
    example_names.update(f'ex-{identity}.png' for identity in retained_single_crystal)
    example_names.add('ex-pd-xray-cwl_lif.png')
    captures = json.loads((ROOT / 'docs/dev/design/app-review-captures.json').read_text())[
        'captures'
    ]
    final_captures = json.loads((ROOT / 'docs/dev/design/app-example-captures.json').read_text())
    assert_image_families([p.name for p in images], example_names, captures, final_captures)
    for file in images:
        assert file.read_bytes()[:8] == b'\x89PNG\r\n\x1a\n', (
            'gate 7: each baseline is a valid PNG'
        )
        assert struct.unpack('>II', file.read_bytes()[16:24]) == (1280, 768), (
            'seam 17: baseline dimensions are the declared 1280 by 768 app viewport'
        )
    inventory = (ROOT / 'docs/dev/design/app-design-inventory.md').read_text()
    for original in sorted((SCREENSHOTS / 'originals').glob('*.png')):
        assert original.name in inventory, (
            f'gate 5: the design review includes original {original.name}'
        )
        counterpart = next(p for p in images if p.name[:2] == original.name[:2])
        assert counterpart.name in inventory, (
            f'gate 5: the design review pairs the actual baseline {counterpart.name}'
        )
    differences = re.search(r'(?ms)^## Differences\s*\n(.*?)(?=^## |\Z)', inventory)
    assert differences is not None, 'gate 5: the inventory records visible differences'
    rows = [
        [cell.strip() for cell in line.strip('|').split('|')]
        for line in differences[1].splitlines()
        if line.startswith('|')
    ]
    assert len(rows) > 2 and rows[0] == ['where', 'original', 'edi', 'class'], (
        'gate 5: each difference pairs the original and edi state with its reason class'
    )
    assert all(
        len(row) == 4 and all(row) and re.fullmatch(r'[OCDSPT](?: \(.+\))?', row[3])
        for row in rows[2:]
    ), 'gate 5: every visible difference names one of the plan-defined justification classes'


def test_adr_records_the_decision_and_comparison_plan():
    file = ROOT / 'docs/dev/adrs/0015-edi-app-stack.md'
    assert file.is_file(), 'gate 1: commit the app-stack ADR before implementing the port'
    text = file.read_text().lower()
    for term in (
        'easydiffractionbeta',
        'gui-components',
        'tauri',
        'typescript',
        'bundle',
        'startup',
        'plot',
        'wasm',
        'licens',
        'reuse',
        'measurement',
        'rietx',
    ):
        assert term in text, (
            f'gate 1: the ADR must cover the agreed decision/comparison criterion {term}'
        )


def oracle_input_bytes(path):
    # The WISH retake and fitted Pawley example are pinned to their current inputs.
    # Earlier witnesses keep the exact archived metadata and stop-rule bridge.
    name = path.relative_to(ROOT)
    pawley = Path('docs/user/cli/pd-xray-cwl_pbso4-lab_pawley/project')
    if (
        name
        in {
            pawley / 'structures/pbso4.edi',
            pawley / 'experiments/lab.edi',
        }
        or name.as_posix() in example_starts.rows()
    ):
        return experiment_blocks.read_source(path)
    relative = name.parts
    if relative[:3] == ('docs', 'user', 'cli') and relative[3] in {
        'pd-neut-tof_ferrite-austenite-beer',
        'pd-neut-tof_ho2bacuo5-wish',
    }:
        data = previous_wish_start(name, experiment_blocks.read_source(path))
        if name.as_posix() in schema_six_inputs.rows():
            data = schema_six_inputs.previous_bytes(name, data, require_current=True)
        return previous_example_description(data)
    if relative[:3] == ('docs', 'user', 'cli') and relative[3] in {
        'pd-neut-cwl_cosio-d20_2k',
        'pd-neut-cwl_cosio-d20_scan-213f',
        'sc-neut-cwl_tb2ti2o7-heidi_simulation',
        'sc-neut-cwl_cosio-heidi',
    }:
        schema_before = schema_six_inputs.previous_profile_bytes(name, path.read_bytes())
        pattern = d20_background.previous_bytes(name, schema_before)
        return example_inputs.previous_bytes(name, pattern)
    data = read_previous(path)
    ceria_titles = {
        CERIA_ROUND_ROBIN: 'Standard, instrument broadening, laboratory X-ray',
        CERIA_ROUND_ROBIN_SAMPLE: 'Nanocrystalline, size and strain, laboratory X-ray',
    }
    if relative[:3] == ('docs', 'user', 'cli') and relative[4:] == ('project', 'project.edi'):
        title = ceria_titles.get(relative[3])
        if title:
            return data.replace(
                f'_metadata.title            "CeO₂ [Fm-3m] · {title}"'.encode(),
                '_metadata.title            "CeO₂ [Fm-3m] · Laboratory X-ray"'.encode(),
                1,
            )
    return data


def test_frozen_oracle_inputs_are_the_committed_fixture_bytes():
    # Before: pre-category LBCO input. After: exact manual/arpls addition, with
    # the original numerical/display expectations retained by adapt_oracles.py.
    # Before: fixed zero-radius/mosaicity Becker-Coppens (deb6c159). After:
    # explicit none (f46766cc); adapt_single_crystal_inputs.py retains all reflection bytes.
    oracle = ORACLE
    assert oracle['corpus'], 'I7: the independent frozen category corpus cannot be empty'
    for case in oracle['corpus']:
        file = ROOT / case['project'] / 'experiments' / (case['experiment'] + '.edi')
        assert hashlib.sha256(oracle_input_bytes(file)).hexdigest() == case['sha256'], (
            'I7: a changed fixture requires an independently reviewed expectation update'
        )
    profiles = {
        case['peakType'] for case in oracle['corpus'] if not case.get('singleCrystal', False)
    }
    assert all(
        not case['peakType']
        and case['scalars']['_experiment_type.sample_form'] == 'single crystal'
        and not any(tag.startswith('_peak.') for tag in case['scalars'])
        for case in oracle['corpus']
        if case.get('singleCrystal', False)
    ), 'I7: declared single-crystal inputs have no powder profile or peak category'
    assert profiles == set(oracle['profiles']), (
        'I7: committed examples cover every declared peak profile'
    )
    display = json.loads(
        (ROOT / 'tests/fixtures/e04_t1/display_oracle.js')
        .read_text()
        .split('var frozen = ', 1)[1]
        .removesuffix(';\n')
    )
    assert display['sources'], 'gate 3: displayed-value expectations must name their .edi sources'
    for relative, digest in display['sources'].items():
        assert hashlib.sha256(oracle_input_bytes(ROOT / relative)).hexdigest() == digest, (
            'gate 3: rendered-value oracle retains independently frozen source bytes'
        )
    assert len({case['tag'] for case in display['cases']}) == len(display['cases']), (
        'gate 3: every display witness is independently collected by QtTest'
    )


def assert_series_oracle_sources(project):
    series = project['series']
    points = {
        'pd-neut-tof_ncaf-wish-5bank_scan-6p': 6,
        'pd-neut-tof_ncaf-wish-5bank_synthetic-100p': 100,
    }
    assert len(series['banks']) == len(set(series['banks'])) and series['points'], (
        'A joint-series oracle retains its complete bank and point identities'
    )
    assert len(series['points']) == points[project['id']], (
        'Each declared public series retains its independently authored point population'
    )
    for relative, digest in series['files'].items():
        name = Path(project['path']) / relative
        source = schema_six_inputs.previous_bytes(name, (ROOT / name).read_bytes())
        assert hashlib.sha256(source).hexdigest() == digest, (
            'Each series bank and point is bound to its independent measured input bytes'
        )


def assert_nio_catalogue_input(nio, case):
    directory = ROOT / 'docs/user/cli' / case / 'project'
    assert nio['samples'] == ['NiO [C_c2/c]'] and nio['origin'] == 'D20 @ ILL, simulated', (
        'The Type IV witness uses the MAGNDATA 1.6 group and names its simulated D20 origin'
    )
    inputs = {
        directory / 'project.edi',
        directory / 'analysis/analysis.edi',
        directory / 'experiments/d20.edi',
        directory / 'structures/nio.edi',
    }
    assert {ROOT / path for path in nio['sources']} == inputs and all(
        path.is_file() for path in inputs
    ), 'The App uses all four committed NiO starting files'
    experiment = directory / 'experiments/d20.edi'
    preimage = schema_six_inputs.previous_profile_bytes(
        experiment.relative_to(ROOT), experiment.read_bytes()
    )
    assert hashlib.sha256(preimage).hexdigest() == (
        '3af147f8abc444a3ba6cd79b6c86553adb48c7df784dd3bddd1c27b2712f23b2'
    ), 'The simulated observations match the independent case provenance'


def registry_order_with_additions(oracle):
    from tests.fixtures.example_catalogue.current_selection import (  # noqa: PLC0415
        CEB6,
        HO_NI,
        LAMN_3T2,
        LBCO_WEB,
        LE_BAIL_APP,
        NIO_TYPE_IV,
        PAWLEY_APP,
        SUCROSE_PAWLEY,
        SYNTHETIC_WISH_SERIES,
        WISH_SERIES,
    )

    expected_ids = [
        project['id']
        for project in oracle['projects']
        if project['id'] not in {LE_BAIL_APP, PAWLEY_APP}
    ]
    for predecessor, addition in [
        ('pd-neut-cwl_cosio-d20_2k', NIO_TYPE_IV),
        (NIO_TYPE_IV, CEB6),
        (CEB6, HO_NI),
        (HO_NI, LAMN_3T2),
        ('pd-neut-tof_ncaf-wish-5bank_start-5', 'pd-neut-tof_lamn-pol-str'),
        ('pd-neut-cwl_lbco-hrpt', LBCO_WEB),
        (LBCO_WEB, 'pd-neut-cwl_lbco-hrpt_nexus'),
        ('pd-neut-cwl_lbco-hrpt_nexus', 'pd-neut-cwl_lbco-hrpt_h5'),
        ('pd-neut-cwl_lbco-hrpt_h5', LE_BAIL_APP),
        ('pd-xray-cwl_pbso4-lab', PAWLEY_APP),
        (PAWLEY_APP, SUCROSE_PAWLEY),
        (SYNTHETIC_WISH_SERIES, WISH_SERIES),
    ]:
        expected_ids.insert(expected_ids.index(predecessor) + 1, addition)
    return expected_ids


def assert_cli_project_inventory(ids):
    cli = ROOT / 'docs/user/cli'
    folders = {p.parent.name for p in cli.glob('*/project') if p.is_dir()}
    archives = {p.parent.name for p in cli.glob('*/project.h5') if p.is_file()}
    assert set(ids) == folders | archives and folders.isdisjoint(archives), (
        'I19: every registered case has exactly one committed project, folder or NeXus archive'
    )
    hrpt = cli / 'pd-neut-cwl_lbco-hrpt'
    hrpt_archive = cli / 'pd-neut-cwl_lbco-hrpt_h5'
    assert archive_members(hrpt_archive / 'project.h5') == sorted(
        path.relative_to(hrpt / 'project').as_posix()
        for path in (hrpt / 'project').rglob('*')
        if path.is_file()
    ), 'The NeXus case contains the full HRPT project inventory'
    assert (
        json.loads((hrpt_archive / 'expected.json').read_text())['quantities']
        == json.loads((hrpt / 'expected.json').read_text())['quantities']
    ), 'The HRPT archive parity regression retains the folder references and regression pins'


def test_existing_projects_oracle_covers_the_registry_without_filters():
    # The manual estimate extension changes only the LBCO experiment source hash;
    # all project-block values, other files and the complete registry stay pinned.
    # The Pr2NiO4 deb6c159 -> f46766cc zero-effect extinction normalization is
    # separately bounded by adapt_single_crystal_inputs.py; all other input pins remain.
    oracle = ORACLE
    registry = REGISTRY
    ids = [p['id'] for p in registry['projects']]
    from tests.fixtures.example_catalogue.current_selection import (  # noqa: PLC0415
        APP_ONLY_IDS,
        HISTORICAL_APP_ONLY_IDS,
        LAMN_3T2,
        NEW_PROJECTS,
        NIO_TYPE_IV,
        PBSO4_LAB,
        public_case_ids,
    )

    expected_app_ids = public_case_ids()
    historic_app_ids = [
        case for case in expected_app_ids if case not in {NIO_TYPE_IV, LAMN_3T2, *NEW_PROJECTS}
    ]
    # The frozen oracle was made while both were listed (ADR-0048 took them off the list).
    unlisted = {PBSO4_LAB, CERIA_ROUND_ROBIN_SAMPLE}
    assert not unlisted & set(expected_app_ids), 'The two former examples are test projects now'
    historic_app_ids = [case for case in ids if case in {*historic_app_ids, *unlisted}]
    app_only_ids = list(APP_ONLY_IDS)
    assert oracle['app_only_ids'] == list(HISTORICAL_APP_ONLY_IDS), (
        'The frozen oracle retains the original app-only cases beside the shared catalogue'
    )
    assert [row['id'] for row in registry['projects'] if row.get('app-only')] == app_only_ids, (
        'The registry must refuse every app-only entry outside the declared list'
    )
    assert oracle['app_ids'] == [
        row for row in ids if row in {*historic_app_ids, *HISTORICAL_APP_ONLY_IDS}
    ], 'The historical app oracle retains its entire registry order'
    metadata = json.loads((ROOT / 'app/examples/metadata.json').read_text())
    assert list(metadata['examples']) == [
        row for row in ids if row in {*expected_app_ids, *app_only_ids}
    ], 'App metadata contains every declared catalogue and app-only identity in order'
    assert_nio_catalogue_input(metadata['examples'][NIO_TYPE_IV], NIO_TYPE_IV)
    assert oracle['catalogue_ids'] == historic_app_ids, (
        'The app oracle must follow the independent owner selection'
    )
    assert [
        row['id'] for row in registry['projects'] if row.get('user-facing')
    ] == expected_app_ids, (
        'App membership must agree with the independent catalogue; fixtures remain registered'
    )
    assert ids == registry_order_with_additions(oracle), (
        'I19: the registry retains the frozen corpus and the declared additions in order'
    )
    assert_cli_project_inventory(ids)
    display = json.loads(
        (ROOT / 'tests/fixtures/e04_t1/display_oracle.js')
        .read_text()
        .split('var frozen = ', 1)[1]
        .removesuffix(';\n')
    )
    for project in oracle['projects']:
        cases = [case for case in display['cases'] if case['path'] == project['path']]
        corpus = [row for row in oracle['corpus'] if row['project'] == project['path']]
        if project['id'] == 'pd-neut-tof_ho2bacuo5-wish':
            assert [row['experiment'] for row in corpus] == [
                'wish_2_9',
                'wish_3_8',
                'wish_4_7',
                'wish_5_6',
            ], 'The FullProf WISH fixture has a unique oracle for each of its four bank pairs'
        data_group = (
            'extinction' if all(row.get('singleCrystal', False) for row in corpus) else 'data'
        )
        assert {case['group'] for case in cases} >= {
            'space_group',
            'experiment_type',
            data_group,
            'engines',
        }, 'gate 3: each frozen project covers every common read-only display family'
        for group in ('experiment_type', data_group):
            assert {case['selection'] for case in cases if case['group'] == group} == set(
                project['experiments']
            ), 'gate 3: read-only displayed values cover every experiment, not only the first'
        if project['analysis'].get('_fitting_mode.type') == 'sequential':
            assert any(case['group'] == 'sequential_fit' for case in cases), (
                'gate 3: scan projects exercise every read-only scan field'
            )
    for project in oracle['projects']:
        if project.get('series'):
            assert_series_oracle_sources(project)
        for dataset in project.get('datasets', []):
            folder = ROOT / project['path']
            if project['id'] == 'pd-xray-cwl_latp-bm01_scan':
                folder = folder.parent / 'scan'
            else:
                folder /= project['analysis']['_sequential_fit.data_dir']
            source = folder / dataset['file']
            assert hashlib.sha256(source.read_bytes()).hexdigest() == dataset['sha256'], (
                'Dataset catalogue and ranges retain independent measured ASCII provenance'
            )
        assert project['structures'] and project['experiments'], (
            'I19: each page-population witness contains real structures and experiments'
        )
        for relative, digest in project['files'].items():
            source = ROOT / project['path'] / relative
            inputs = oracle_input_bytes(source)
            assert hashlib.sha256(inputs).hexdigest() == digest, (
                'I19: all project-block expectations retain input provenance'
            )
