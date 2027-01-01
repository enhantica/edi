"""Owner 9d8a4cae6: structure controls, magnetic controls and Save image groups."""

import json
import re
import subprocess

import pytest
from bs4 import BeautifulSoup

from tests.fixtures.node_runtime import environment_node
from tests.fixtures.tutorial_cases.browser import observe_html
from tests.fixtures.tutorial_cases.contract import ROOT
from tests.fixtures.tutorial_cases.presentation import svg_documents, svg_identity
from tests.integration.py.test_scan_app_contract import block, lexical_mask
from tests.integration.py.test_tutorial_empty_project import api
from tests.integration.py.test_tutorial_report_basis import Scripts
from tests.system.py.test_tutorial_delivered_views import (
    delivered_views,  # noqa: F401 - shared real report fixture
)
from tests.system.py.test_tutorial_delivered_views import (
    test_every_delivered_view_places_save_image_rightmost_in_its_own_group as check_save_group,
)
from tests.system.py.test_tutorial_pattern_toolbar import control_icons, expected_control_icon


@pytest.fixture(scope='module')
def structure_views(tmp_path_factory, delivered_views):  # noqa: F811 - shared module fixture
    folder = tmp_path_factory.mktemp('structure-toolbars')
    results = {'report-crystal': delivered_views['report']}
    for case, kind in [
        ('pd-neut-cwl_lbco-hrpt', 'crystal'),
        ('pd-neut-cwl_cosio-d20_2k', 'magnetic'),
    ]:
        project = api().Project.load(ROOT / 'tests/fixtures/projects' / case / 'project')
        project.report.html_offline = True
        view = project.display.structure()
        parsed = Scripts(view._repr_html_())
        assert len(parsed.frames) == 1, (
            'Gate 9: the public structure display supplies its real view'
        )
        results['notebook-' + kind] = observe_html(parsed.frames[0], folder / ('notebook-' + kind))
        if kind == 'magnetic':
            results['report-' + kind] = observe_html(
                project.report.as_html(offline=True, excluded=['data', 'reflections']),
                folder / ('report-' + kind),
            )
    return results


def structure_buttons(magnetic):
    source = (ROOT / 'app/qml/Components/StructureToolbar.qml').read_text()
    result = []
    for match in re.finditer(r'ChartToolButton\s*\{(.*?)\n\s*\}', source, re.DOTALL):
        body = match[1]
        identity = re.search(r'objectName:\s*"structure.toolbar.([^"]+)"', body)
        icons = control_icons(body)
        tips = re.findall(r'qsTr\("([^"]+)"\)', body)
        if re.search(r'toolTip:\s*Session\.categoryTitle\("atom_site_moment"\)', body):
            tips = ['Magnetic moments']
        if (
            not identity
            or not icons
            or not tips
            or identity[1] in {'polyhedra', 'save', 'saveImage'}
        ):
            continue
        if identity[1] == 'moments' and not magnetic:
            continue
        if identity[1] == 'reset':
            result.extend({'icon': None, 'tips': ['View along ' + axis]} for axis in 'abc')
        if identity[1] == 'projection':
            icons.reverse()
        result.append({'icons': icons, 'tips': tips})
    assert result, 'Gate 9: the structure toolbar is read from the independent app QML'
    return result


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize(
    'surface', ['report-crystal', 'notebook-crystal', 'report-magnetic', 'notebook-magnetic']
)
def test_structure_controls_order_icons_and_magnetic_controls_match_qml(surface, structure_views):
    figures = [
        item for item in structure_views[surface]['figures'] if 'structure-figure' in item['kind']
    ]
    assert len(figures) == 1 and figures[0]['canvas'], (
        'Gate 9: compare a real rendered structure view, including the magnetic case'
    )
    controls = figures[0]['controls']
    assert len(controls) >= 2 and [row['tag'] for row in controls[:2]] == ['SELECT', 'SELECT'], (
        'Gate 9: structure views begin with the app colour-scheme and atoms selectors'
    )
    assert controls[0]['options'] == ['Jmol', 'VESTA'], (
        'Gate 9: the first structure selector has the app colour schemes'
    )
    assert controls[1]['title'].startswith('Atoms:'), 'Gate 9: the second selector chooses atoms'
    magnetic = surface.endswith('magnetic')
    assert len(controls[1]['options']) == (5 if magnetic else 3), (
        'Gate 9: magnetic structures add the app magnetic atom choices'
    )
    wanted = structure_buttons(magnetic)
    buttons = [row for row in controls[2:] if row['title'] != 'Save image']
    assert len(buttons) == len(wanted), (
        'Gate 9: the structure view has the complete app control set'
    )
    references = json.loads((ROOT / 'tests/fixtures/tutorial_cases/glyphs.json').read_text())[
        'toolbar'
    ]
    for actual, expected in zip(buttons, wanted, strict=True):
        assert actual['title'] in expected['tips'], (
            'Gate 9: structure tooltips and control order match the app QML'
        )
        if expected.get('icon', '') is None:
            assert actual['text'].strip() == expected['tips'][0][-1], (
                'Gate 9: the app axis controls draw their a, b and c letters'
            )
        else:
            icons = svg_documents(BeautifulSoup(actual['html'], 'html.parser'))
            reference = references[expected_control_icon(actual, expected)]
            assert len(icons) == 1 and svg_identity(icons[0]) == (
                reference['path_sha256'],
                reference['viewBox'],
            ), 'Gate 9: the structure toolbar uses each glyph from the shared app font'


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('surface', ['notebook-crystal', 'report-magnetic', 'notebook-magnetic'])
def test_each_structure_view_has_the_separate_rightmost_save_image_group(surface, structure_views):
    check_save_group('report', {'report': structure_views[surface]})


def route_choices(expression, targets):
    result = subprocess.run(
        [
            str(environment_node()),
            '-e',
            """
            const [expression, targets] = JSON.parse(require('node:fs').readFileSync(0, 'utf8'));
            const select = new Function(
                'view', 'measCalcTab', ...targets, 'return (' + expression + ');'
            );
            const items = targets.map(imageItem => ({ imageItem }));
            const choices = [];
            for (const available of [true, false]) {
                for (const singleCrystal of [true, false]) {
                    for (const singleCrystals of [true, false]) {
                        choices.push(select(
                            { singleCrystals }, { available, singleCrystal }, ...items
                        ));
                    }
                }
            }
            process.stdout.write(JSON.stringify(choices));
            """,
        ],
        input=json.dumps([expression, list(targets)]),
        capture_output=True,
        text=True,
        check=False,
    )
    assert result.returncode == 0, 'The live Save image route must evaluate for both crystal types'
    return json.loads(result.stdout)


@pytest.mark.parametrize(
    'component',
    [
        'PatternChart',
        'SingleCrystalChart',
        'CorrelationChart',
        'ScanViewChart',
        'EvolutionChart',
        'StructureView',
    ],
)
def test_every_app_view_reaches_a_save_image_control(component):
    routes = {
        'PatternChart': {'pattern': {'chartView': 'ProjectPatternChart'}},
        'SingleCrystalChart': {
            'meascalc': {
                'measCalcCrystal': 'SingleCrystalChart',
                'measCalcPowder': 'MeasCalcChart',
            },
        },
        'CorrelationChart': {'correlations': {'correlationChart': 'CorrelationChart'}},
        'ScanViewChart': {
            'stacked': {'stackedCrystals': 'SingleCrystalChart', 'stackedChart': 'ScanViewChart'},
            'map': {'mapChart': 'ScanViewChart'},
        },
        'EvolutionChart': {'evolution': {'evolutionChart': 'EvolutionChart'}},
        'StructureView': {'structure': {'structureView': 'StructureView'}},
    }
    folder = ROOT / 'app/qml/Components'
    main_view = (folder / 'MainView.qml').read_text(encoding='utf-8')
    shared = lexical_mask(block(main_view, 'SaveImageButton {'))
    button = block(
        (folder / 'SaveImageButton.qml').read_text(encoding='utf-8'), 'ChartToolButton {'
    )
    assert all(
        binding in shared
        for binding in (
            '[view.currentKey]',
            'target: source',
            'anchors.left: parent.left',
            'anchors.bottom: parent.bottom',
        )
    ), 'The shared lower-left Save image button must capture the active tab'
    assert all(
        binding in button
        for binding in (
            'fontIcon: "ed:save-an-image"',
            'toolTip: qsTr("Save image")',
            'enabled: save.target !== null',
            'onClicked: save.grab()',
        )
    ), 'The actual Save image control must use the shared glyph and trigger the capture'
    for tab, variants in routes[component].items():
        route = re.search(rf'^\s*"{tab}":([^\n]+)', shared, re.MULTILINE)
        assert route, 'Each supported tab must declare a Save image route'
        targets = set(re.findall(r'(\w+)\.imageItem\b', route[1]))
        assert targets == variants.keys(), (
            'Each Save image route must capture its actual tab views'
        )
        branch_targets = {
            'meascalc': ['measCalcCrystal'] * 2 + ['measCalcPowder'] * 2 + [None] * 4,
            'stacked': ['stackedCrystals', 'stackedChart'] * 4,
        }
        if tab in branch_targets:
            expression = route[1].strip().removesuffix(',')
            assert route_choices(expression, variants) == branch_targets[tab], (
                'Save image must select the designated single-crystal and powder views in order'
            )
        for target, view_type in variants.items():
            assert re.search(rf'\b{view_type}\s*\{{\s*id:\s*{target}\b', main_view), (
                'Each Save image target must be an instance of the expected tab view'
            )
