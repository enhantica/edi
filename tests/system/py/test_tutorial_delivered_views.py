"""Owner 37570e232 to 9d8a4cae6: app readouts, shared drawing and complete view toolbars."""

import csv
import json
import re
import shutil
from copy import deepcopy

import pytest
from bs4 import BeautifulSoup

from tests.fixtures.tutorial_cases.browser import observe_html
from tests.fixtures.tutorial_cases.contract import ROOT
from tests.fixtures.tutorial_cases.pipeline import render_lesson_pages, stage
from tests.fixtures.tutorial_cases.presentation import svg_documents, svg_identity
from tests.integration.py.test_tutorial_empty_project import api
from tests.system.py.test_tutorial_pattern_toolbar import app_buttons, assert_app_toolbar

REFERENCE = json.loads((ROOT / 'tests/fixtures/tutorial_cases/app_chart.json').read_text())
with (ROOT / 'data/palettes/main.tsv').open(newline='') as table:
    MAIN = {
        (row['role'], row['index']): row['light'] for row in csv.DictReader(table, delimiter='\t')
    }
# ADR-0084 gives the first experiment position 0 and the first structure position 2.
HOVER_COLOURS = {
    'meas.0': MAIN['figure', '0'],
    'calc': MAIN['total_calculation', '0'],
    'bkg': MAIN['background', '0'],
    'resid': MAIN['difference', '0'],
    'bragg.0': MAIN['figure', '2'],
}


def native_notebook_views(folder, views):
    root = stage(folder / 'conversion')
    lesson = '3.2'
    notebook = {'nbformat': 4, 'nbformat_minor': 5, 'metadata': {}, 'cells': []}
    for index, (expression, view) in enumerate(views, start=1):
        notebook['cells'].append({
            'cell_type': 'code',
            'execution_count': index,
            'metadata': {},
            'source': expression,
            'outputs': [
                {
                    'output_type': 'display_data',
                    'metadata': {},
                    'data': {'text/html': view._repr_html_()},
                }
            ],
        })
    (root / f'docs/user/tutorials/lesson-{lesson}.ipynb').write_text(json.dumps(notebook))
    conversion = render_lesson_pages(root)
    assert conversion.returncode == 0, (
        'Gate 9: native notebook conversion preserves the actual report outputs: '
        + conversion.stdout
        + conversion.stderr
    )
    page = root / f'website/surfaces/docs/python/tutorials/lessons/{lesson}.md'
    assert page.is_file(), 'Gate 9: comparison uses a native converted notebook page'
    from bs4 import BeautifulSoup  # noqa: PLC0415 - parse the actual converted page

    frames = BeautifulSoup(page.read_text(), 'html.parser').find_all('iframe')
    assert len(frames) == len(views), 'Gate 9: the native page retains every actual view document'
    return [frame.get('srcdoc') or (page.parent / frame['src']).read_text() for frame in frames]


@pytest.fixture(scope='module')
def delivered_views(tmp_path_factory):
    folder = tmp_path_factory.mktemp('shared-delivered-views')
    fixture = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
    project = api().Project.load(fixture)
    project.analysis.calculate()
    project.report.html_offline = True
    report = project.report.as_html(offline=True, excluded=['data', 'reflections'])
    frames = native_notebook_views(
        folder,
        [
            ('project.display.pattern()', project.display.pattern()),
            ('project.display.parameters.free()', project.display.parameters.free()),
        ],
    )
    reference = {
        **REFERENCE,
        # The browser codec projects this app coordinate to seven significant figures.
        'tick': REFERENCE['tick'] | {'x': float(f'{REFERENCE["tick"]["x"]:.7g}')},
        'hover_button': next(
            button['tips'][0] for button in app_buttons() if button['id'].endswith('.hover')
        ),
    }
    # Offline Plotly and the converted notebook can each occupy a busy software Chromium.
    results = {
        'report': observe_html(report, folder / 'report', reference=reference, wall_timeout=90)
    }
    for index, (kind, page) in enumerate(zip(('pattern', 'parameters'), frames, strict=True)):
        results[kind] = observe_html(
            page, folder / ('notebook-' + str(index)), reference=reference, wall_timeout=90
        )
    pattern = json.loads(project.report.model().to_json())['experiments'][0]['pattern']
    results['legend'] = pattern['legend']
    results['structure_count'] = len(list((fixture / 'structures').glob('*.edi')))
    return results


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('surface', ['report', 'pattern'])
@pytest.mark.parametrize('target', ['point', 'tick'])
def test_hover_box_matches_the_app_readout_including_miller_indices(
    surface, target, delivered_views
):
    actual = delivered_views[surface]['hovers'].get(target, {})
    assert actual.get('distance', 1) < 1e-8, (
        'Gate 9: the browser hovers the actual nontrivial app reference point or Bragg tick'
    )
    lines = [row['text'] for row in REFERENCE[target]['lines']]
    assert any(all(line in box['text'] for line in lines) for box in actual.get('boxes', [])), (
        'Gate 9: one visible hover box contains every app line, not a per-curve label: '
        + repr(lines)
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('surface', ['report', 'pattern'])
def test_bragg_ticks_use_the_actual_app_structure_colour(surface, delivered_views):
    ticks = [row for row in delivered_views[surface]['traces'] if row.get('yaxis') == 'y2']
    assert ticks, 'Gate 9: the real browser draws Bragg ticks from the measured case'
    expected = HOVER_COLOURS[REFERENCE['tick']['style']]

    assert all(
        (row.get('marker') or {}).get('color', (row.get('line') or {}).get('color', '')).lower()
        == expected.lower()
        for row in ticks
    ), 'Gate 9: Bragg ticks follow the actual app structure colour without a palette offset'


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('surface', ['report', 'pattern'])
@pytest.mark.parametrize('target', ['point', 'tick'])
def test_hover_lines_and_segments_have_the_apps_semantic_colours(surface, target, delivered_views):
    lines = REFERENCE[target]['lines']
    boxes = delivered_views[surface]['hovers'][target].get('boxes', [])
    boxes = [box for box in boxes if all(line['text'] in box['text'] for line in lines)]
    assert boxes, 'Gate 9: hover colour checks observe one complete app readout'
    for line in lines:
        segments = line['segments'] or [{'text': line['text'], 'style': line['style']}]
        for segment in segments:
            if not segment['style']:
                continue
            colour = HOVER_COLOURS[segment['style']].lstrip('#')
            rgb = 'rgb(' + ', '.join(str(int(colour[i : i + 2], 16)) for i in (0, 2, 4)) + ')'
            assert any(
                span['text'] == segment['text'] and rgb in {span['colour'], span['fill']}
                for box in boxes
                for span in box['spans']
            ), 'Gate 9: each hover line or rich-text segment has its exact app semantic colour'


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('surface', ['report', 'pattern'])
def test_bragg_structure_labels_have_the_app_structure_icon_and_colour(surface, delivered_views):
    labels = delivered_views[surface]['structureLabels']
    assert labels, 'Gate 9: the Bragg row names its structure with the app structure icon'
    references = json.loads((ROOT / 'tests/fixtures/tutorial_cases/glyphs.json').read_text())[
        'toolbar'
    ]
    reference = references['ed:structure']
    expected_icon = (reference['path_sha256'], reference['viewBox'])
    colour = HOVER_COLOURS[REFERENCE['tick']['style']]
    rgb = 'rgb(' + ', '.join(str(int(colour[i : i + 2], 16)) for i in (1, 3, 5)) + ')'
    assert any(
        label['colour'] == rgb
        and expected_icon
        in [
            svg_identity(icon)
            for icon in svg_documents(BeautifulSoup(label['html'], 'html.parser'))
        ]
        for label in labels
    ), 'Gate 9: Bragg labels use the same app per-structure colour and glyph'


def drawing_without_document_typography(request):
    drawing = deepcopy(request)
    layout = drawing['layout']
    defaults = {
        key: value for key, value in layout['font'].items() if key in {'family', 'size', 'color'}
    }

    def remove_document_font(owner, key='font'):
        font = owner.get(key)
        if isinstance(font, dict):
            for property_name, default in defaults.items():
                if font.get(property_name) == default:
                    font.pop(property_name, None)
            if not font:
                del owner[key]

    remove_document_font(layout)
    for name in ('legend', 'hoverlabel'):
        if name in layout:
            remove_document_font(layout[name])
    for annotation in layout.get('annotations', []):
        remove_document_font(annotation)
    for key, axis in layout.items():
        if not re.fullmatch(r'[xy]axis\d*', key):
            continue
        remove_document_font(axis, 'tickfont')
        title = axis.get('title')
        if isinstance(title, str):
            axis['title'] = {'text': title}
        elif isinstance(title, dict):
            remove_document_font(title)
    return drawing


def chart_spec_with_checked_pane_spacing(view, structure_count):
    assert view['requests'], 'Gate 9: observe an actual Plotly request from the delivered view'
    spec = drawing_without_document_typography(view['requests'][0])
    layout = spec['layout']
    height = layout['height'] - layout['margin']['t'] - layout['margin']['b']
    gap = view['drawingFontSizes'][0]
    assert height > 0 and gap > 0, 'Gate 9: compare the panes in the actual plot area'
    assert structure_count > 0, 'Gate 9: the committed fixture has structures for the Bragg pane'
    domains = [layout[axis].pop('domain') for axis in ('yaxis', 'yaxis2', 'yaxis3')]
    assert domains[0][1] == pytest.approx(1) and domains[-1][0] == pytest.approx(0), (
        'Gate 9: the first and last panes meet the top and bottom of the plot area'
    )
    gaps = [
        (upper[0] - lower[1]) * height
        for upper, lower in zip(domains[:-1], domains[1:], strict=True)
    ]
    assert gaps == pytest.approx([gap, gap]), 'Gate 9: both gaps are one em in this document'
    # ADR-0021 fixes 18 px per structure and splits the remaining panes 70/30.
    bragg_height = 18 * structure_count
    stretching = height - 2 * gap - bragg_height
    heights = [(high - low) * height for low, high in domains]
    assert heights == pytest.approx([0.7 * stretching, bragg_height, 0.3 * stretching]), (
        'Gate 9: the Bragg height and main/residual split follow ADR-0021 for the saved fixture'
    )
    return spec


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_report_and_native_notebook_page_share_the_chart_spec_apart_from_document_typography(
    delivered_views,
):
    # The figures use their own document font size for the space between panes.
    structures = delivered_views['structure_count']
    assert chart_spec_with_checked_pane_spacing(
        delivered_views['report'], structures
    ) == chart_spec_with_checked_pane_spacing(delivered_views['pattern'], structures), (
        'Gate 9: both views share the complete chart spec apart from declared document typography'
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_report_atom_table_and_notebook_parameter_table_share_stripes_and_padding(tmp_path):
    fixture = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
    copied = shutil.copytree(fixture, tmp_path / 'project')
    project = api().Project.load(copied)
    project.analysis.fit(verbosity='off')
    model = json.loads(project.report.model().to_json())
    assert model['fitted'] and model['parameters'], (
        'Gate 9: the real fit supplies admitted parameters to both surfaces'
    )
    report = project.report.as_html(offline=True, excluded=['data', 'reflections'])
    (native_page,) = native_notebook_views(
        tmp_path, [('project.display.fit.results()', project.display.fit.results())]
    )
    report_tables = observe_html(report, tmp_path / 'report', reference=REFERENCE)['tables']
    notebook_tables = observe_html(native_page, tmp_path / 'notebook', reference=REFERENCE)[
        'tables'
    ]
    headers = [
        '#',
        'datablock',
        'category',
        'entry',
        'parameter',
        'units',
        'start',
        'value',
        's.u.',
        'change',
    ]
    notebook = [table for table in notebook_tables if table['headers'] == headers]
    assert len(notebook) == 1, 'Gate 9: the delivered notebook renders the fitted parameters once'
    assert not any(table['headers'] == headers for table in report_tables), (
        'ADR-0036: the report has no table of all fitted parameters; each stands in its own group'
    )
    atoms = [
        table for table in report_tables if table['headers'][:5] == ['id', 'type', 'x', 'y', 'z']
    ]
    assert len(atoms) == 1, 'ADR-0036: the report lists the atoms of its one structure'
    assert (
        notebook[0]['cells'][: len(atoms[0]['cells'])]
        == atoms[0]['cells'][: len(notebook[0]['cells'])]
        and notebook[0]['stripes'] == atoms[0]['stripes']
    ), 'Gate 9: tables of both surfaces have identical computed padding and row stripes'


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('surface', ['report', 'pattern'])
def test_all_eight_pattern_buttons_are_present_on_report_and_notebook(surface, delivered_views):
    figures = [
        figure
        for figure in delivered_views[surface]['figures']
        if 'pattern-figure' in figure['kind']
    ]
    assert len(figures) == 1, 'Gate 9: each comparison surface contains its one actual pattern'
    wanted = [
        button for button in app_buttons() if not button['id'].endswith(('.save', '.saveImage'))
    ]
    assert len(wanted) >= 8, 'Gate 9: the app reference retains all eight pattern controls'
    actual = [button for button in figures[0]['controls'] if button['title'] != 'Save image']
    assert_app_toolbar(actual, wanted, legend=delivered_views['legend'])


def test_notebook_layer_adds_no_chart_or_parameter_table_overrides():
    paths = list((ROOT / 'website/surfaces/docs/assets').glob('*.css'))
    forbidden = []
    for path in paths:
        source = re.sub(r'/\*.*?\*/', '', path.read_text(), flags=re.DOTALL)
        for selector, body in re.findall(r'([^{}]+)\{([^{}]*)\}', source):
            if (
                re.search(r'notebook', selector, re.IGNORECASE)
                and re.search(
                    r'\b(table|thead|tbody|tr|td|th)\b|plotly|pattern-figure|structure-figure',
                    selector,
                )
                and re.search(r'padding|background|border|stroke|fill', body)
            ):
                forbidden.append(path.name + ': ' + selector.strip())
    assert not forbidden, (
        'Gate 9: the notebook docs layer adds no chart or table drawing overrides: '
        + repr(forbidden)
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('surface', ['report', 'pattern'])
def test_every_delivered_view_places_save_image_rightmost_in_its_own_group(
    surface, delivered_views
):
    figures = delivered_views[surface]['figures']
    assert figures, 'Gate 9: Save image is checked on actually rendered views'
    for figure in figures:
        controls = figure['controls']
        assert controls and controls[-1]['title'] == 'Save image', (
            'Gate 9: Save image is the final toolbar control for every report and notebook view'
        )
        save = controls[-1]
        assert all(save['rect']['left'] >= other['rect']['right'] for other in controls[:-1]), (
            'Gate 9: Save image is geometrically rightmost, after the other controls'
        )
        gaps = [
            right['rect']['left'] - left['rect']['right']
            for left, right in zip(controls[:-2], controls[1:-1], strict=True)
            if right['rect']['left'] >= left['rect']['right']
        ]
        gap = save['rect']['left'] - controls[-2]['rect']['right'] if len(controls) > 1 else 0
        assert gap > min(gaps, default=0) + 0.5, (
            'Gate 9: Save image is separated from reset by a group gap wider than ordinary spacing'
        )
        reference = json.loads((ROOT / 'tests/fixtures/tutorial_cases/glyphs.json').read_text())[
            'toolbar'
        ]['ed:save-an-image']
        icons = svg_documents(BeautifulSoup(save['html'], 'html.parser'))
        assert len(icons) == 1 and svg_identity(icons[0]) == (
            reference['path_sha256'],
            reference['viewBox'],
        ), 'Gate 9: Save image uses the shared app camera glyph'
        assert not figure['snapshots'], (
            'Gate 9: no notebook or report view retains a bottom-right camera button'
        )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('surface', ['report', 'pattern'])
def test_each_delivered_pattern_hides_the_default_plotting_toolbar(surface, delivered_views):
    assert delivered_views[surface]['modebar'] is False, (
        'Gate 9: report and notebook patterns both disable the plotting library default toolbar'
    )


@pytest.mark.parametrize('damage', ['panel-domain', 'measured-intensity', 'tick-colour'])
def test_document_typography_exception_preserves_all_chart_geometry_and_data(damage):
    original = {
        'traces': [
            {
                'y': [13.25, 18.5],
                'marker': {'color': '#c58a03'},
                'textfont': {'color': '#c58a03'},
            },
        ],
        'layout': {
            'yaxis': {'domain': [0.3, 1], 'title': 'Intensity'},
            'font': {'family': 'Print', 'size': 12},
        },
    }
    changed = json.loads(json.dumps(original))
    changed['layout']['font'] = {'family': 'Site', 'size': 16}
    changed['layout']['yaxis']['tickfont'] = {'size': 16}
    changed['layout']['yaxis']['title'] = {'text': 'Intensity', 'font': {'size': 16}}
    assert drawing_without_document_typography(changed) == drawing_without_document_typography(
        original
    ), 'Gate 9: only the declared document typography varies between shared drawings'
    if damage == 'panel-domain':
        changed['layout']['yaxis']['domain'][0] = 0.5
    elif damage == 'measured-intensity':
        changed['traces'][0]['y'][0] += 2.25
    else:
        changed['traces'][0]['textfont']['color'] = '#8b9762'
        assert drawing_without_document_typography(changed) != drawing_without_document_typography(
            original
        ), 'Gate 9: document typography cannot hide a change to the colour of trace labels'
        changed['traces'][0]['textfont']['color'] = '#c58a03'
        changed['traces'][0]['marker']['color'] = '#8b9762'
    assert drawing_without_document_typography(changed) != drawing_without_document_typography(
        original
    ), 'Gate 9: geometry, intensity and per-structure colours cannot hide as typography changes'
