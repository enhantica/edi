"""Project entry controls follow the requested button and ordered-popup design."""

import re
import sys
from pathlib import Path

import edi
import pytest

from tests.conftest import tree_bytes_with_normalized_project_metadata
from tests.fixtures.project_exports import powder

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / 'app/qml/Pages/Project/GetStartedGroup.qml'
TOKEN = re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|\w+(?:\.\w+)*|[^\s]')


def objects(source):
    tokens = (
        [lexeme for lexeme in TOKEN.findall(source) if not lexeme.startswith(('//', '/*'))]
        if isinstance(source, str)
        else source
    )
    stack = []
    for index, lexeme in enumerate(tokens):
        if lexeme == '{':
            kind = tokens[index - 1] if index else ''
            if kind == ':' and index >= 2:
                kind = tokens[index - 2]
            stack.append((kind, index))
        elif lexeme == '}' and stack:
            kind, start = stack.pop()
            yield kind, tokens[start + 1 : index]


def labels(tokens):
    return [
        tokens[index + 4][1:-1].removesuffix('…').removesuffix('...')
        for index in range(len(tokens) - 5)
        if tokens[index : index + 4] == ['text', ':', 'qsTr', '(']
        and tokens[index + 4].startswith('"')
    ]


def test_get_started_declares_exactly_the_three_project_actions():
    source = SOURCE.read_text(encoding='utf-8')
    groups = [
        body
        for kind, body in objects(source)
        if kind == 'SideBarGroup' and contains(body, 'objectName: "group.getStarted"')
    ]
    assert len(groups) == 1, 'The Project page declares one project action group'
    assert contains(groups[0], 'title: qsTr("Project")'), 'The sidebar group is titled Project'
    assert contains(groups[0], 'icon: "ed:project"'), (
        'The sidebar uses the application-bar Project glyph'
    )
    buttons = [body for kind, body in objects(groups[0]) if kind.endswith('SideBarButton')]
    assert [
        tuple(body[body.index('objectName') : body.index('objectName') + 3]) for body in buttons
    ] == [
        ('objectName', ':', '"project.create"'),
        ('objectName', ':', '"project.load"'),
        ('objectName', ':', '"project.saveAs"'),
    ], 'The Project group owns exactly the ordered Create, Load and Save actions'
    for button, full, short in zip(
        buttons[:2], ['Create a new project', 'Load project'], ['Create', 'Load'], strict=True
    ):
        assert contains(button, f'text: buttons.wholeLabels ? qsTr("{full}") : qsTr("{short}")'), (
            'Each project action selects its own full or compact caption from the common row'
        )
    assert contains(buttons[2], 'text: qsTr("Save project as")'), (
        'Save retains its full requested caption in the same button row'
    )


@pytest.mark.parametrize(
    ('page', 'full', 'tooltip'),
    [
        ('Analysis/AliasesGroup', 'Add alias', 'Add an alias for an offered parameter'),
        ('Analysis/ConstraintsGroup', 'Add constraint', 'Add a constraint'),
        ('Analysis/SequentialExtractGroup', 'Add rule', 'Add an extraction rule'),
        ('Structure/AtomSitesGroup', 'Add atom site', 'Add an atom site'),
    ],
)
def test_a_narrow_add_button_names_its_object_in_the_tooltip(page, full, tooltip):
    source = (ROOT / f'app/qml/Pages/{page}.qml').read_text(encoding='utf-8')
    caption = f'text: buttons.wholeLabels ? qsTr("{full}") : qsTr("Add")'
    buttons = [
        body
        for kind, body in objects(source)
        if kind.endswith('SideBarButton') and contains(body, caption)
    ]
    assert len(buttons) == 1, 'One button adds a row and shortens its caption to Add'
    [button] = buttons
    assert any(
        contains(button, f'ToolTip.text: {condition} qsTr("{tooltip}")')
        for condition in (
            'buttons.wholeLabels ? "" :',
            'enabled ?',
            # Why nothing can be added comes first.
            (
                'group.constraints && group.constraints.addBlocked !== "" '
                '? group.constraints.addBlocked : buttons.wholeLabels ? "" :'
            ),
        )
    ), 'The narrow button says in its tooltip what it adds'


def contains(tokens, source):
    expected = TOKEN.findall(source)
    return any(tokens[index : index + len(expected)] == expected for index in range(len(tokens)))


def check_load_popup(source):
    menus = [
        body
        for kind, body in objects(source)
        if kind == 'EaElements.Menu' and contains(body, 'objectName: "project.load.menu"')
    ]
    assert len(menus) == 1, 'One Load project popup owns native choices and registered imports'
    menu = menus[0]
    entries = [body for kind, body in objects(menu) if kind == 'LoadMenuItem']
    assert len(entries) == 4, (
        'Load declares three native entries and one common import template, '
        'without separate per-program GUI entries'
    )
    assert [labels(body) for body in entries[:3]] == [
        ['Open project folder'],
        ['Open project zip'],
        ['Open project from URL'],
    ], 'The Load popup declares folder, zip and URL in order before its import template'
    components = [body for kind, body in objects(menu) if kind == 'Component']
    assert len(components) == 1 and contains(components[0], 'id: importItem'), (
        'Registered programs share one import component rather than separate GUI importers'
    )
    assert [body for kind, body in objects(components[0]) if kind == 'LoadMenuItem'] == [
        entries[3]
    ], 'The sole import component owns the common fourth menu-entry template'
    assert contains(entries[3], '"project.import." + importer.key'), (
        'Common import action identity follows the registry descriptor key'
    )
    assert contains(entries[3], 'qsTr("Import %1…").arg(importer.program)'), (
        'The common import template names its registered program without separate GUI entries'
    )
    builders = [body for kind, body in objects(menu) if kind == 'Component.onCompleted']
    assert len(builders) == 1, 'The Load popup builds its registered entries once on completion'
    builder = builders[0]
    assert contains(builder, 'const importers = Session.projectImporters();'), (
        'The import entries come from the common core registry, including further programs'
    )
    assert contains(builder, 'for (let i = 0; i < importers.length; ++i) {'), (
        'Every registered importer gets an entry in registry order without a fixed program count'
    )
    assert contains(builder, 'const importer = importers[i];') and contains(
        builder,
        'const item = importItem.createObject(loadMenu.contentItem, { importer: importer }',
    ), 'Every generated menu item receives its own descriptor from the common registry'
    assert contains(builder, 'item.triggered.connect(() => group.importProject(importer));'), (
        'Every generated program action uses the common guarded import path'
    )
    assert contains(
        builder, 'const at = group.menuIndexAfter(loadMenu, importHeader);'
    ) and contains(builder, 'loadMenu.insertItem(at + i, item);'), (
        'Generated import choices are inserted after their header in registry order'
    )


def test_load_popup_declares_the_native_and_program_choices_in_order():
    check_load_popup(SOURCE.read_text(encoding='utf-8'))


def check_save_popup(source):
    menus = [
        body
        for kind, body in objects(source)
        if kind == 'EaElements.Menu' and contains(body, 'objectName: "project.saveAs.menu"')
    ]
    assert len(menus) == 1, 'One Save popup owns the native choices and registered exports'
    menu = menus[0]
    entries = [body for kind, body in objects(menu) if kind == 'LoadMenuItem']
    assert [labels(body) for body in entries[:3]] == [
        ['As project folder'],
        ['As project zip'],
        ['As NeXus file'],
    ], 'The Save menu preserves the folder, zip and NeXus project choices in order'
    assert len(entries) == 4 and contains(entries[3], '"project.export." + exporter.key'), (
        'The Save menu has one shared template for all external export actions'
    )
    assert contains(
        entries[3], 'text: exporter !== null ? qsTr("As %1…").arg(exporter.program) : ""'
    ), 'Each export caption displays the program from its own descriptor'
    assert contains(entries[3], 'hint: exporter !== null ? exporter.hint : ""'), (
        'Each export choice displays its registered format hint'
    )
    copies = [body for kind, body in objects(menu) if kind == 'EaElements.CheckBox']
    assert len(copies) == 1 and contains(copies[0], 'text: qsTr("Stay in this project")'), (
        'The Save menu describes the native copy choice by where the open project stays'
    )
    assert contains(copies[0], 'text: qsTr("save a copy")') and contains(
        copies[0], 'color: EaStyle.Colors.textSecondary'
    ), 'The native copy choice has a secondary-colour save-a-copy hint'
    assert [
        label for kind, body in objects(menu) if kind == 'LoadMenuHeader' for label in labels(body)
    ] == ['EasyDiffraction project', 'Export to another program (always a copy)'], (
        'The native project choices and external copies have separate menu headings'
    )
    (builder,) = [body for kind, body in objects(menu) if kind == 'Component.onCompleted']
    assert all(
        contains(builder, statement)
        for statement in (
            'const exporters = Session.projectExporters();',
            'const at = group.menuIndexAfter(saveMenu, exportHeader);',
            'for (let i = 0; i < exporters.length; ++i) {',
            'const exporter = exporters[i];',
            'const item = exportItem.createObject(saveMenu.contentItem, { exporter: exporter })',
            'item.triggered.connect(() => group.exportCopy(exporter.program));',
            'saveMenu.insertItem(at + i, item);',
        )
    ), 'The popup inserts and routes every registered program in the common registry order'


def test_save_as_popup_keeps_native_choices_and_orders_registered_exporters():
    check_save_popup(SOURCE.read_text(encoding='utf-8'))
    registry = (ROOT / 'core/src/project_import.cpp').read_text(encoding='utf-8')
    exporters = registry.split('project_exporters() {', 1)[1].split('\n}', 1)[0]
    assert re.findall(r'\{"([^"]+)",\s*program_export::file_kinds\("([^"]+)"\)', exporters) == [
        ('cryspy', 'cryspy'),
        ('FullProf', 'fullprof'),
        ('GSAS-II', 'gsas-ii'),
        ('MAUD', 'maud'),
        ('Jana2020', 'jana'),
        ('TOPAS', 'topas'),
    ], 'The ordered menu registry uses the shared file-kind list for each exporter'
    publication = (ROOT / 'core/src/program_export.cpp').read_text(encoding='utf-8')
    file_kinds = publication.split('file_kinds(const std::string& tag) {', 1)[1].split('\n}', 1)[0]
    assert {
        tag: re.findall(r'"(\.[^"]+)"', kinds)
        for tag, kinds in re.findall(r'\{"([^"]+)",\s*\{([^}]+)\}\}', file_kinds)
    } == {
        'cryspy': ['.rcif'],
        'fullprof': ['.pcr', '.dat', '.irf', '.int', '.hkl'],
        'gsas-ii': ['.gpx'],
        'maud': ['.par'],
        'jana': ['.m40', '.m41', '.m50', '.m90'],
        'topas': ['.inp', '.xye'],
    }, 'The shared lists name every target file kind from the main job to its companions'
    session = (ROOT / 'app/src/session.cpp').read_text(encoding='utf-8')
    bridge = session.split('Session::projectExporters() const {', 1)[1].split('\n}', 1)[0]
    assert 'for (const auto& kind : exporter.files)' in bridge and 'files.join(' in bridge, (
        'The menu descriptor joins every registered file kind into the displayed hint'
    )
    dialog = (ROOT / 'app/qml/Main.qml').read_text(encoding='utf-8')
    boxes = [
        body
        for kind, body in objects(dialog)
        if kind == 'EaElements.CheckBox' and contains(body, 'objectName: "saveAs.copy"')
    ]
    assert len(boxes) == 1 and contains(boxes[0], 'text: qsTr("Stay in this project")'), (
        'The Save dialog uses the same checkbox caption as the menu'
    )
    assert contains(boxes[0], 'Accessible.description: saveAsCopyHint.text'), (
        'The Save dialog links the checkbox to its copy hint'
    )
    assert any(
        contains(body, 'id: saveAsCopyHint')
        and contains(body, 'text: qsTr("save a copy")')
        and contains(body, 'color: EaStyle.Colors.textSecondary')
        for kind, body in objects(dialog)
        if kind == 'EaElements.Label'
    ), 'The Save dialog gives the checkbox the same visible secondary hint'


@pytest.mark.skipif(
    sys.platform == 'win32', reason='Directory symlinks require Windows privileges'
)
def test_shared_export_returns_the_published_copy(tmp_path):
    source = powder.write_project(tmp_path / 'source')
    original = tree_bytes_with_normalized_project_metadata(source)
    unrelated = tmp_path / 'unrelated'
    nested = unrelated / 'nested'
    nested.mkdir(parents=True)
    sentinel = unrelated / 'keep.txt'
    sentinel.write_text('Unrelated data\n', encoding='utf-8')
    hop = tmp_path / 'hop'
    hop.symlink_to(nested, target_is_directory=True)
    requested = hop / '..' / 'copy'
    destination = tmp_path / 'copy'

    project = edi.Project.load(source)
    result = Path(project.export('TOPAS', requested))
    assert result == destination / 'project.inp' and result.is_file(), (
        'The shared export returns the main job in the published destination'
    )
    files = sorted(destination.iterdir())
    assert sorted(path.suffix for path in files) == ['.inp', '.txt', '.xye'] and all(
        path.is_file() and path.stat().st_size > 0 for path in files
    ), 'The published copy contains the TOPAS job, pattern and notes with data'
    assert (destination / 'export_notes.txt').is_file(), 'The text sidecar contains export notes'
    assert not (unrelated / 'copy').exists(), (
        'The alternate destination remains absent after export'
    )
    assert sentinel.read_text(encoding='utf-8') == 'Unrelated data\n', (
        'The export preserves the unrelated directory and its contents'
    )
    assert tree_bytes_with_normalized_project_metadata(source) == original, (
        'The shared export preserves the original project byte for byte'
    )

    published = tree_bytes_with_normalized_project_metadata(destination)
    with pytest.raises((ValueError, RuntimeError), match='already exists'):
        project.export('TOPAS', requested)
    assert tree_bytes_with_normalized_project_metadata(destination) == published, (
        'A refused repeat leaves the existing exported copy byte for byte'
    )
