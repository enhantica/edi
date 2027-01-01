"""Check the report producer and its actual offline browser rendering."""

import html
import json
import re
import shutil
from pathlib import Path

import edi
import pytest

from tests.fixtures.report_evolution.observe_browser import observe
from tests.integration.py.test_report_save_workflow import command

ROOT = Path(__file__).resolve().parents[3]


PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_yalo3-al2o3-spodi/project'
MODEL = re.compile(r'<script[^>]*id="edi-report-model"[^>]*>(.*?)</script>', re.DOTALL)
# The authored Al2O3 and YAlO3 phases occupy two separate Bragg rows. The
# approved Main light palette gives them figure colours 2 and 3.
BRAGG = (
    ('Al2O3', '#DB7A12', 'rgb(219, 122, 18)', 1.5),
    ('YAlO3', '#2E8F8A', 'rgb(46, 143, 138)', 0.5),
)
MEASURED = '<span style="color:#618EC8">meas</span>'
CALCULATED = '<span style="color:#E5533D">calc</span>'
BACKGROUND = '<span style="color:#8A8A8A">bkg</span>'
TITLES = (f'{MEASURED}, {CALCULATED}, {BACKGROUND}', f'{MEASURED} \u2212 {CALCULATED}')


def production_model(document):
    match = MODEL.search(document)
    assert match is not None, 'The actual HTML producer embeds its report model'
    return match, json.loads(match[1])


def check_producer(pattern):
    assert pattern['legend'] is False, 'The producer defaults to its hidden legend'
    browser = pattern['browser']
    assert (browser['main_title'], browser['residual_title']) == TITLES, (
        'The producer orders the coloured operands and leaves commas and the minus uncoloured'
    )
    assert browser['bragg_rows'] == len(BRAGG), 'The producer includes both authored Bragg rows'
    labels = [row for row in browser['annotations'] if row.get('yref') == 'y2']
    assert [(row['text'], row['y'], row['icon']) for row in labels] == [
        (f'<span style="color:{colour}">{name}</span>', centre, 'ed:structure')
        for name, colour, _, centre in BRAGG
    ], 'The producer emits both authored labels with approved ink, icons and physical row centres'


@pytest.mark.parametrize(
    'surface', ['python-html', 'notebook', 'python-file', 'core-file', 'cli-save', 'cli-output']
)
def test_all_html_surfaces_deliver_the_same_shared_renderer(tmp_path, surface):
    path = shutil.copytree(PROJECT, tmp_path / 'project')
    report_settings = path / 'reports/report.edi'
    report_settings.parent.mkdir(exist_ok=True)
    report_settings.write_text(
        '_edi.schema_version 3\n_report.html true\n_report.pdf false\n'
        '_report.html_offline false\n',
        encoding='utf-8',
    )
    project = edi.Project.load(path)
    output = path / 'reports' / (project.name + '.html')
    if surface == 'python-html':
        text = project.report.as_html(offline=False)
    elif surface == 'notebook':
        text = html.unescape(project.report._repr_html_())
    else:
        if surface == 'python-file':
            project.report.save_html(output, offline=False)
        elif surface == 'core-file':
            project.report.save()
        else:
            result = command(
                path, *(['--output', str(output), '--online'] if surface == 'cli-output' else [])
            )
            assert result.returncode == 0, (
                'The actual CLI renderer surface executes: ' + result.stderr
            )
        text = output.read_text()
    assert (ROOT / 'data/report/report.js').read_text() in text, (
        'Each HTML, notebook and saved-file route embeds the shared renderer '
        'that the browser gates execute'
    )

    _, model = production_model(text)
    check_producer(model['experiments'][0]['pattern'])


def render_pattern(document):
    return observe(
        document,
        extra_observer="""(() => {
      const plot = document.querySelector('.pattern-figure');
      const axis = plot._fullLayout?.yaxis2;
      return {
        legend: plot.layout?.showlegend,
        titles: [plot.layout?.yaxis?.title?.text, plot.layout?.yaxis3?.title?.text],
        braggLabels: [...plot.querySelectorAll('.pattern-row-label')].map(label => ({
          text: label.textContent.trim(),
          colour: getComputedStyle(label.querySelector('span')).color,
          top: parseFloat(label.style.top)
        })),
        braggRange: axis?.range,
        pane: [axis?._offset, axis?._length]
      };
    })()""",
    )


@pytest.fixture(scope='module')
def rendered_pattern():
    project = edi.Project.load(PROJECT)
    document = project.report.as_html(offline=True)
    match, model = production_model(document)
    pattern = model['experiments'][0]['pattern']
    check_producer(pattern)
    hidden = render_pattern(document)
    # The producer's default is off. Change only that flag to exercise the
    # renderer's other input; every title, coordinate and trace still comes from edi.
    pattern['legend'] = True
    visible_document = document[: match.start(1)] + json.dumps(model) + document[match.end(1) :]
    return {False: hidden, True: render_pattern(visible_document)}


@pytest.mark.parametrize('legend', [False, True], ids=['legend-hidden', 'legend-visible'])
def test_delivered_renderer_consumes_the_models_legend_flag(rendered_pattern, legend):
    expected, pages = legend, rendered_pattern[legend]
    for page in pages.values():
        assert page['errors'] == [] and len(page['patterns']) == 1, (
            'The actual delivered script executes and reaches exactly one Plotly pattern offline'
        )
        assert page['extra']['legend'] is expected, (
            'HTML honours both independently declared legend states'
        )


@pytest.mark.parametrize('legend', [False, True], ids=['legend-hidden', 'legend-visible'])
def test_delivered_renderer_draws_each_coloured_bragg_label_at_its_row(rendered_pattern, legend):
    pages = rendered_pattern[legend]
    for page in pages.values():
        assert page['errors'] == [] and page['ready'], (
            'The actual browser draws the complete produced plot without errors'
        )
        assert len(page['extra']['braggLabels']) == len(BRAGG), (
            'The browser draws exactly the two authored Bragg rows'
        )
        assert page['extra']['braggRange'] == [0, 2], (
            'The browser gives the two Bragg rows their two-unit pane'
        )
        top, height = page['extra']['pane']
        for name, _, colour, centre in BRAGG:
            found = [item for item in page['extra']['braggLabels'] if item['text'] == name]
            assert len(found) == 1 and found[0]['colour'] == colour, (
                'Each independently named Bragg row is visibly labelled in its '
                'declared style colour'
            )
            # CSS serializes top with limited decimal precision. Compare in
            # CSS pixels to the independently authored row coordinates.
            target = top + height * (2 - centre) / 2
            assert found[0]['top'] == pytest.approx(target, abs=0.001), (
                'The Bragg label sits at its authored row centre within one thousandth CSS pixel'
            )


@pytest.mark.parametrize('legend', [False, True], ids=['legend-hidden', 'legend-visible'])
def test_delivered_renderer_retains_main_and_residual_title_segments(rendered_pattern, legend):
    pages = rendered_pattern[legend]
    for page in pages.values():
        assert page['errors'] == [] and page['ready'], (
            'The actual browser draws the complete produced plot without errors'
        )
        assert tuple(page['extra']['titles']) == TITLES, (
            'Main and residual titles retain the operands, approved colours and plain separators'
        )
