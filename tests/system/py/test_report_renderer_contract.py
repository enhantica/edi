"""Run the delivered report script against hand-authored presentation values, offline."""

import html
import json
from pathlib import Path

import edi
import pytest

from tests.fixtures.report_evolution.observe_browser import observe
from tests.integration.py.test_report_save_workflow import command
from tests.integration.py.test_report_storage import source

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize(
    'surface', ['python-html', 'notebook', 'python-file', 'core-file', 'cli-save', 'cli-output']
)
def test_all_html_surfaces_deliver_the_same_shared_renderer(tmp_path, surface):
    path = source(
        tmp_path, ['_report.html true', '_report.pdf false', '_report.html_offline false']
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


def render_pattern(legend):
    rows = [('Alpha phase', '#123456', 0.5), ('Beta phase', '#789abc', 1.5)]
    traces = [{'x': [10, 20], 'y': [2, 3], 'line': {'color': '#13579b'}}]
    traces += [
        {
            'yaxis': 'y2',
            'x': [x, x],
            'y': [centre - 0.25, centre + 0.25],
            'line': {'color': colour},
        }
        for (_, colour, centre), x in zip(rows, [12, 16], strict=True)
    ]
    title = '<span style="color:#13579b">meas</span> - <span style="color:#b97531">calc</span>'
    pattern = {
        'legend': legend,
        'x': {'title': '2theta (deg)', 'min': 10, 'max': 20},
        'series': [{'kind': kind} for kind in ['measured', 'bragg', 'bragg']],
        'layout': [
            {'pane': 'main', 'fixed_px': 0, 'stretch': 0.8},
            {'pane': 'bragg', 'fixed_px': 50, 'stretch': 0},
            {'pane': 'residual', 'fixed_px': 0, 'stretch': 0.2},
        ],
        'browser': {
            'fixed_height': 50,
            'bottom_axis': 'y3',
            'bragg_rows': 2,
            'annotations': [
                {
                    'text': f'<span style="color:{colour}">{name}</span>',
                    'yref': 'y2',
                    'y': centre,
                    'icon': 'ed:atom-sites',
                }
                for name, colour, centre in rows
            ],
            'main_title': title,
            'residual_title': title,
            'shapes': [],
            'traces': traces,
        },
    }
    model = {'experiments': [{'pattern': pattern}]}
    document = (
        '<!doctype html><div class="pattern-figure" data-index="0" style="height:400px"></div>'
    )
    document += (
        '<script id="edi-report-model" type="application/json">' + json.dumps(model) + '</script>'
    )
    assets = ROOT / 'data/report'
    for script in ('vendor/plotly-cartesian-3.7.0.min.js', 'report.js'):
        document += '<script>' + (assets / script).read_text() + '</script>'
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
          y: axis?.p2l(parseFloat(label.style.top) - axis._offset)
        }))
      };
    })()""",
    )


@pytest.fixture(scope='module')
def rendered_pattern():
    return {legend: render_pattern(legend) for legend in [False, True]}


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
        assert page['errors'] == [] and page['ready']
        for name, colour, centre in [
            ('Alpha phase', 'rgb(18, 52, 86)', 0.5),
            ('Beta phase', 'rgb(120, 154, 188)', 1.5),
        ]:
            found = [item for item in page['extra']['braggLabels'] if item['text'] == name]
            assert len(found) == 1 and found[0]['colour'] == colour, (
                'Each independently named Bragg row is visibly labelled in its '
                'declared style colour'
            )
            assert found[0]['y'] == pytest.approx(centre, abs=1e-6), (
                'The Bragg label stays at its actual row centre in Bragg-pane coordinates'
            )


@pytest.mark.parametrize('legend', [False, True], ids=['legend-hidden', 'legend-visible'])
def test_delivered_renderer_retains_main_and_residual_title_segments(rendered_pattern, legend):
    pages = rendered_pattern[legend]
    for page in pages.values():
        assert page['errors'] == [] and page['ready']
        main, residual = page['extra']['titles']
        for title in (main, residual):
            assert (
                'meas' in title and 'calc' in title and '#13579b' in title and '#b97531' in title
            ), (
                'Every main and residual title retains the separately coloured '
                'operands and plain separator'
            )
