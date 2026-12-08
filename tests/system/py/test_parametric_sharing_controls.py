"""Shared-group edits exercise the production Qt parameter and undo paths."""

import re

import pytest

from tests.integration.app import native_actor
from tests.integration.py.test_scan_app_contract import APP, lexical_mask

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
        # A slider's handle uses the live number as a position. Its value tooltip is text.
        if re.fullmatch(r'\s*sliderRow\.selected\s*\?\s*Math\.min\(.*\)\s*:\s*0\s*', expression):
            continue
        if re.search(raw_value, uncertainty.sub('', expression)) or (
            binding.group().strip().startswith('parameter:')
            and re.match(rf'{item}\s*$', expression)
        ):
            yield binding.start()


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
        problems.extend(
            f'{relative}:{qml.count(chr(10), 0, colour.start()) + 1} uses constrained magenta'
            for colour in _MAGENTA.finditer(qml)
        )
        if relative in _PARAMETER_EDITORS | _EDITOR_BASES:
            continue
        problems.extend(
            f'{relative}:{qml.count(chr(10), 0, read) + 1} bypasses the badge-bearing renderer'
            for read in _unbadged_reads(qml)
        )
    assert not problems, (
        'Live parameter values use the badge-bearing editors and no constrained magenta:\n'
        + '\n'.join(problems)
    )
