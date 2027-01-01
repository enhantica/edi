"""Shared-group edits exercise the production Qt parameter and undo paths."""

import re

import pytest

from tests.integration.app import native_actor
from tests.integration.py.test_scan_app_contract import (
    APP,
    block,
    control_type,
    item,
    lexical_mask,
    object_id,
    property_value,
    source,
)

CASES = (
    'bulk_shared_is_one_undo',
    'column_follows_fitting_mode',
    'group_edits_and_undo',
    'unshareable_rows_explain_why',
)
NATIVE_FILE = 'tst_parametric_sharing.qml'
NATIVE_SELECTORS = {
    f'test_sharing_controls[{case}]': f'ParametricSharing::test_{case}' for case in CASES
}
streamed_actor = native_actor.streamed_actor


@pytest.mark.parametrize('case', CASES)
def test_sharing_controls(case, streamed_actor):
    streamed_actor.run(f'ParametricSharing::test_{case}')


_PARAMETER_EDITORS = {'Components/ParameterCell.qml', 'Components/ParameterField.qml'}
_EDITOR_BASES = {
    'Base/Gui/Components/ListViewParameter.qml',
    'Base/Gui/Elements/ParamTextField.qml',
}
_MAGENTA = re.compile(
    r"""\bAppColors\s*\.\s*constrained\b|["'](?:#(?:c2185b|f48fb1|ff00ff|f0f)|magenta)["']""",
    re.IGNORECASE,
)
_FILE_VALUE = re.compile(r'\.\s*file(?:Edit)?Value\b(?!\s*[!=]==)')
_PARAMETER_NAMES = re.compile(r'\bParameterItem\s+(\w+)')
_VALUE_BINDING = re.compile(
    r"""(?m)(?:^|[;{])\s*(?:(?:readonly\s+)?property\s+(?:string|var)\s+\w+|"""
    r"""["']?(?:text|displayText|number|toolTipText|ToolTip\.text|fieldValue|valueText|menuValue|"""
    r"""shownValue|fullText|value|parameter)["']?)\s*:\s*"""
)


def _unbadged_reads(qml):
    names = set(_PARAMETER_NAMES.findall(qml)) | {'parameter'}
    members = '|'.join(sorted(names))
    item = rf'\b(?:[\w.]+\s*\.\s*)?(?:{members})\b'
    alias_source = re.compile(rf'\b(\w+)\s*[:=]\s*({item})\s*(?=[;\n}}])')
    for alias, _ in alias_source.findall(qml):
        names.add(alias)
    members = '|'.join(sorted(names))
    reference = rf'\b(?:[\w.]+\s*\.\s*)?(?:{members}|parameterNamed\([^()\n]*\))'
    raw_value = rf'{reference}\s*(?:\?\.|\.)\s*value\b'
    # The uncertainty formatter uses the value's magnitude to choose precision.
    uncertainty = re.compile(rf'NumberText\.error\([^,]+,\s*0,\s*{raw_value}\s*\)')

    for read in _FILE_VALUE.finditer(qml):
        yield read.start()
    for binding in _VALUE_BINDING.finditer(qml):
        expression = re.split(r'\n\s*\w[\w.]*\s*:\s+|;', qml[binding.end() :], maxsplit=1)[0]
        # A slider's handle uses the live number as a position.
        if re.fullmatch(r'\s*sliderRow\.selected\s*\?\s*Math\.min\(.*\)\s*:\s*0\s*', expression):
            continue
        if re.search(raw_value, uncertainty.sub('', expression)) or (
            binding.group().strip().startswith('parameter:')
            and re.match(rf'{item}\s*$', expression)
        ):
            yield binding.start()


def _mask_badged_slider_tooltip(qml):
    slider_name = 'parameters.slider'
    slider = item(qml, slider_name)
    assert control_type(qml, slider_name) == 'EaElements.Slider', (
        'The Analysis value tooltip must use the shared slider'
    )
    assert property_value(slider, 'badgeItem') == 'sliderRow.selected', (
        'The slider badge must follow the parameter whose value is displayed'
    )
    value = property_value(slider, 'toolTipText')
    assert value == 'NumberText.entered(sliderRow.selected)', (
        'The value tooltip must display the selected parameter as its field does, and nothing '
        'when the selection is empty'
    )
    tooltip = object_id(source('qml/Base/Gui/Elements/Slider.qml'), 'toolTip')
    badge = block(tooltip, 'ValueBadge {')
    assert (
        property_value(tooltip, 'reason') == '!control.enabled && control.T.ToolTip.text !== ""'
        and property_value(tooltip, 'text')
        == 'reason ? control.T.ToolTip.text : control.toolTipText'
        and property_value(tooltip, 'markBadge') == 'valueBadge'
    ), (
        'The shared tooltip must display the supplied value with its drawn mark and keep the '
        'disabled reason separate'
    )
    assert property_value(badge, 'item') == 'toolTip.reason ? null : control.badgeItem', (
        'The glyph is derived from the selected parameter only in the value tooltip'
    )
    pattern = r'(?m)^([ \t]*toolTipText:[ \t]*)' + re.escape(value) + r'[ \t]*$'
    masked, count = re.subn(pattern, r'\1""', slider)
    assert count == 1, 'Exclude only the verified slider value binding from the badge scan'
    return qml.replace(slider, masked, 1)


# What the scan finds although nothing is drawn without its mark: the palette's third model colour,
# which is no status; the text that ParameterCell draws with the mark and its columns measure; the
# value of a DerivedCell, which draws its own mark.
_NO_BYPASS = {
    'Base/Gui/Style/Colors.qml': "'#F48FB1'",
    'Globals/NumberText.qml': (
        'return item.fileValue !== "" && (item.fileSu !== "" && !item.suUndefined || '
        'significantDigitsOf(item.fileValue) <= digits) ? item.fileValue : '
        'parameter(item.value, uncertainty, digits)'
    ),
    'Pages/Structure/AtomSiteMomentGroup.qml': (
        'shownValue: componentItem ? componentItem.fileValue'
    ),
}


def _mask_known(relative, qml):
    known = _NO_BYPASS.get(relative)
    if known is None:
        return qml
    assert qml.count(known) == 1, f'The reviewed place in {relative} is one exact binding'
    return qml.replace(known, ' ' * len(known))


def test_current_parameter_values_use_the_status_badge_renderers():
    bypasses = (
        'Label { text: row.parameter.fileValue }',
        'Text {\n property ParameterItem entry\n text:\n NumberText.full(entry.value)\n}',
        (
            'Item {\n property ParameterItem entry\n property var copy: entry\n'
            ' Text { text: copy.value }\n}'
        ),
        'Binding { target: label; property: "text"; value: row.parameter.value }',
        'Label { text: Session.project.parameterNamed("cell.length_a")?.value }',
        'Label {\n property string caption: row.parameter.value.toString()\n text: caption\n}',
    )
    for bypass in bypasses:
        assert list(_unbadged_reads(bypass)), (
            'A custom parameter value renderer must trip the badge gate'
        )
    assert not list(
        _unbadged_reads(
            'NumberLabel { number: row.parameter.fileValue !== "" ? row.parameter.fileSu : '
            'NumberText.error(row.parameter.uncertainty, 0, row.parameter.value) }'
        )
    ), 'The uncertainty display may use the live value to choose precision'

    problems = []
    for path in sorted((APP / 'qml').rglob('*.qml')):
        relative = path.relative_to(APP / 'qml').as_posix()
        qml = lexical_mask(path.read_text(encoding='utf-8'))
        qml = _mask_known(relative, qml)
        problems.extend(
            f'{relative}:{qml.count(chr(10), 0, colour.start()) + 1} uses constrained magenta'
            for colour in _MAGENTA.finditer(qml)
        )
        if relative in _PARAMETER_EDITORS | _EDITOR_BASES:
            continue
        if relative == 'Pages/Analysis/ParametersGroup.qml':
            qml = _mask_badged_slider_tooltip(qml)
        problems.extend(
            f'{relative}:{qml.count(chr(10), 0, read) + 1} bypasses the badge-bearing renderer'
            for read in _unbadged_reads(qml)
        )
    assert not problems, (
        'Live parameter values use the badge-bearing editors and no constrained magenta:\n'
        + '\n'.join(problems)
    )
