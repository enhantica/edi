"""Declaration supplement; filter, input, geometry and undo use the Qt actor."""

import re
import shutil
import subprocess
import sys
from pathlib import Path

from tests.integration.py.test_scan_app_contract import block, item, property_value
from tests.integration.py.test_table_and_about_contract import properties, qml_objects

ROOT = Path(__file__).resolve().parents[3]


def test_analysis_free_header_declares_the_owner_radio_popup(tmp_path):
    group = (ROOT / 'app/qml/Pages/Analysis/ParametersGroup.qml').read_text()
    popup = ROOT / 'app/qml/Pages/Analysis/FreeHeaderMenu.qml'
    assert popup.is_file(), 'The Analysis free-header popup must be declared in the app module'
    source = popup.read_text()
    header = item(group, 'parameters.freeHeader')
    assert 'Qt.RightButton' not in header, 'The free header must accept a normal left click'
    marker, signal = (
        ('TapHandler {', 'onTapped') if 'TapHandler {' in header else ('MouseArea {', 'onClicked')
    )
    assert property_value(block(header, marker), signal) == 'freeMenu.open()', (
        'The free header left-click opens its menu with the declared window position'
    )
    color = property_value(header, 'color')
    if re.fullmatch(r'group\.\w+', color):
        color = property_value(group, color.split('.')[-1])
    assert 'Qt.PointingHandCursor' in header and 'themeAccent' in color, (
        'The free header must declare the hand cursor and accent hover feedback'
    )
    assert 'shown parameter' not in source and 'Applies to the rows' not in source, (
        'The lean free-header menu must omit the retired title and footer'
    )
    assert 'choosable: false' in source or 'checkable: false' in source, (
        'Mixed remains a displayed state that cannot be chosen'
    )
    state_row = block(source, 'component StateRow:')
    layout = block(source, 'Column {')
    assert (
        property_value(block(group, 'delegate: EaElements.MenuItem {'), 'height')
        == 'EaStyle.Sizes.comboBoxHeight'
    ), 'The actual category filter delegate must retain its shared dropdown pitch'
    row_height = property_value(state_row, 'implicitHeight')
    spacing = property_value(layout, 'spacing')
    assert row_height in spacing and 'EaStyle.Sizes.comboBoxHeight' in spacing, (
        'Popup text height and inter-row gap must derive the filter dropdown pitch'
    )
    assert (
        'EaStyle.Sizes.comboBoxHeight'
        in (ROOT / 'app/qml/Components/SearchableComboBox.qml').read_text()
    ), 'The shared combobox renderer must retain the filter dropdown row pitch'
    assert property_value(source, 'padding') == '0' and all(
        property_value(layout, edge) == 'AppSizes.listItemPadding'
        for edge in ('topPadding', 'bottomPadding')
    ), 'The popup puts its shared vertical inset on the column exactly once'
    assert not re.search(
        r'(?m)^\s*(?:padding|horizontalPadding|leftPadding|rightPadding)\s*:',
        layout.split('StateRow {', 1)[0],
    ), 'The column must leave horizontal space inside its reachable rows'
    assert property_value(state_row, 'width') == 'menu.availableWidth' and all(
        property_value(state_row, edge) == 'AppSizes.listItemPadding'
        for edge in ('leftPadding', 'rightPadding')
    ), 'A full-width row keeps the shared horizontal insets inside its click target'
    for state in ('Free', 'Fixed'):
        assert f'qsTr("{state} · all %1").arg(menu.shown.length)' in source, (
            'Free and Fixed must each render one text with exact counts and single dot spacing'
        )
    assert (
        'qsTr("Mixed · %1 free · %2 fixed").arg(menu.freeCount).arg(menu.fixedCount)' in source
    ), 'Mixed must render one text with exact free/fixed counts and single dot spacing'
    legend = (ROOT / 'app/qml/Components/ChartLegend.qml').read_text()
    assert property_value(block(legend, 'delegate: IconLine {'), 'height') == 'legend.rowHeight', (
        'The actual legend delegate must apply the caller-selected row height'
    )
    assert property_value(legend, 'rowHeight') == 'AppSizes.legendRowHeight', (
        'Pattern legend rows must retain their original shared spacing default'
    )
    structure = (ROOT / 'app/qml/Components/StructureView.qml').read_text()
    assert (
        property_value(item(structure, 'structure.view.legend'), 'rowHeight')
        == 'AppSizes.structureLegendRowHeight'
    ), 'The actual structure legend must select its amended midpoint spacing'
    midpoint = re.sub(
        r'\s+',
        '',
        property_value(
            (ROOT / 'app/qml/Style/AppSizes.qml').read_text(), 'structureLegendRowHeight'
        ),
    )
    assert midpoint == 'Math.round((legendRowHeight+EaStyle.Sizes.comboBoxHeight)/2)', (
        'Structure spacing must derive halfway between pattern and dropdown spacing'
    )

    assert_shared_radio_indicators()
    assert_radio_lint_covers_base(tmp_path)


def assert_radio_lint_covers_base(tmp_path):
    # The lint formerly skipped Base wholesale. A second drawing there must be refused too.
    checker = Path('tools/checks/radio_buttons.py')
    shutil.copytree(ROOT / 'tools/checks', tmp_path / 'tools/checks')
    planted = tmp_path / 'app/qml/Base/Gui/Elements/OtherChoice.qml'
    planted.parent.mkdir(parents=True)
    planted.write_text(
        'import QtQuick.Controls\nAbstractButton { Accessible.role: Accessible.RadioButton }\n',
        encoding='utf-8',
    )
    result = subprocess.run(
        [sys.executable, str(tmp_path / checker)],
        capture_output=True,
        text=True,
        timeout=8,
        check=False,
    )
    assert result.returncode == 1 and planted.name in result.stderr, (
        'Radio lint must report a hand-drawn radio under Base outside the one shared override: '
        + result.stdout
        + result.stderr
    )


def assert_shared_radio_indicators():
    """Previously each of three components could draw a radio; all callers now share the base."""
    qml = ROOT / 'app/qml'
    base = qml / 'Base/Gui/Elements/RadioButton.qml'
    users = set()
    problems = []
    for path in sorted(qml.rglob('*.qml')):
        if path == base:
            continue
        source = path.read_text(encoding='utf-8')
        aliases = {
            alias
            for alias, _ in re.findall(
                r'\bcomponent\s+(\w+)\s*:\s*((?:\w+\.)*(?:Choice)?RadioButton)\s*\{', source
            )
        }
        for kind, body in qml_objects(source):
            name = kind.rsplit('.', 1)[-1]
            bindings = dict(properties(body))
            if name in {'RadioButton', 'ChoiceRadioButton'} | aliases:
                users.add(path.relative_to(qml).as_posix())
                if 'indicator' in bindings:
                    problems.append(f'{path.relative_to(qml)} replaces the shared indicator')
            elif bindings.get('Accessible.role') == 'Accessible.RadioButton':
                problems.append(
                    f'{path.relative_to(qml)} presents a radio without the shared control'
                )
    assert not problems, 'Only the base RadioButton draws an indicator: ' + '; '.join(problems)
    assert base.is_file(), 'The app provides the corrected radio in its EasyApplication override'
    assert {
        'Main.qml',
        'Components/AssistantAccountList.qml',
        'Components/AssistantComposer.qml',
        'Components/ChoiceRadioButton.qml',
        'Pages/Analysis/FreeHeaderMenu.qml',
        'Pages/Analysis/SharedHeaderMenu.qml',
        'Pages/Experiment/DatasetsGroup.qml',
        'Pages/Experiment/ExperimentsGroup.qml',
        'Pages/Experiment/LinkedStructureGroup.qml',
    } <= users, (
        'Dialog, account, menu, Analysis, linked-structure and dataset radios all use the base'
    )
