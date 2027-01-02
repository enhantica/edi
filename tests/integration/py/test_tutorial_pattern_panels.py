"""Owner 25826cf2e: report/notebook Plotly specs retain the app's three framed panes.

Reference: app/qml/Components/PatternChart.qml, PaneGrid's closed Rectangle border,
mainView / braggView / residualView and paneGap = em (ADR-0021).
The authored browser input tests layout only; it supplies no diffraction truth.
The existing report-basis gate proves notebook/report drawing-code identity.
"""

import copy
import json
import subprocess

import pytest

from tests.fixtures.node_runtime import NODE_SECONDS
from tests.fixtures.public_verification import comparison_data, comparison_states
from tests.fixtures.tutorial_cases.contract import ROOT


def assert_app_panel_structure(plot):
    layout = plot['layout']
    domains = [layout.get(key, {}).get('domain') for key in ['yaxis', 'yaxis2', 'yaxis3']]
    assert all(isinstance(value, list) and len(value) == 2 for value in domains), (
        'Gate 9: the measured powder chart has three separate pattern, Bragg and residual domains'
    )
    for low, high in domains:
        assert 0 <= low < high <= 1, (
            'Gate 9: every framed panel has positive height inside the chart'
        )
    assert domains[0][0] > domains[1][1] and domains[1][0] > domains[2][1], (
        'Gate 9: positive gaps separate the three panels as in the app chart'
    )
    for index, y in enumerate(['y', 'y2', 'y3']):
        x = ['x', 'x2', 'x3'][index]
        for key in [y.replace('y', 'yaxis'), x.replace('x', 'xaxis')]:
            axis = layout.get(key, {})
            assert axis.get('showline') is True and axis.get('mirror') in {
                True,
                'all',
                'ticks',
                'allticks',
            }, (
                'Gate 9: every panel has a full frame, its top line and a line above Bragg ticks: '
                + key
            )
            assert axis.get('linecolor') not in {None, '', 'transparent', 'rgba(0,0,0,0)'}, (
                'Gate 9: panel frames use a visible axis colour rather than transparent lines'
            )
        assert layout[x.replace('x', 'xaxis')].get('anchor') == y, (
            'Gate 9: each x frame belongs to its own panel rather than joining the three'
        )
    for trace in plot['traces']:
        y = trace.get('yaxis', 'y')
        assert trace.get('xaxis', 'x') == y.replace('y', 'x'), (
            'Gate 9: pattern, tick and residual traces use their own framed panel'
        )


def authored_pattern(rows):
    return {
        'legend': True,
        'x': {'title': '2θ (°)', 'min': 12.5, 'max': 137.25},
        'layout': [
            {'pane': 'main', 'stretch': 0.7, 'fixed_px': 0},
            {'pane': 'bragg', 'stretch': 0, 'fixed_px': 8 + 24 * rows},
            {'pane': 'residual', 'stretch': 0.3, 'fixed_px': 0},
        ],
        'series': [{'kind': 'measured'}],
        'browser': {
            'fixed_height': 8 + 24 * rows,
            'bottom_axis': 'y3',
            'main_title': 'Intensity',
            'residual_title': 'meas - calc',
            'bragg_rows': rows,
            'annotations': [],
            'shapes': [],
            'traces': [
                {'name': name, 'yaxis': y, 'x': [12.5, 137.25], 'y': [1.25, 2.5]}
                for name, y in [
                    ('meas', 'y'),
                    ('calc', 'y'),
                    ('background', 'y'),
                    ('Bragg', 'y2'),
                    ('meas - calc', 'y3'),
                ]
            ],
        },
    }


@pytest.mark.parametrize(('height', 'em', 'rows'), [(360, 13, 1), (780, 19, 3)])
def test_delivered_report_spec_matches_the_apps_three_framed_panels(tmp_path, height, em, rows):
    data = tmp_path / 'authored.json'
    data.write_text(json.dumps({'height': height, 'em': em, 'pattern': authored_pattern(rows)}))
    result = subprocess.run(
        [
            'node',
            str(ROOT / 'tests/fixtures/tutorial_cases/observe_pattern.cjs'),
            str(ROOT / 'data/report/report.js'),
            str(data),
        ],
        text=True,
        capture_output=True,
        check=False,
        timeout=NODE_SECONDS,
    )
    assert result.returncode == 0, (
        'Gate 9: the delivered drawing program executes its actual Plotly call: ' + result.stderr
    )
    calls = json.loads(result.stdout)
    assert len(calls) == 1, 'Gate 9: each measured pattern creates one chart specification'
    assert_app_panel_structure(calls[0])


@pytest.mark.parametrize(
    'escape',
    [
        'top-frame',
        'bragg-frame',
        'residual-frame',
        'first-gap',
        'second-gap',
        'trace-panel',
        'transparent-frame',
    ],
)
def test_panel_observer_rejects_missing_frames_joined_domains_and_shared_trace_axes(escape):
    layout = {
        'yaxis': {'domain': [0.5, 1]},
        'yaxis2': {'domain': [0.3, 0.4]},
        'yaxis3': {'domain': [0, 0.2]},
    }
    for x, y in [('x', 'y'), ('x2', 'y2'), ('x3', 'y3')]:
        layout[x.replace('x', 'xaxis')] = {'anchor': y}
    for axis in layout.values():
        axis.update(showline=True, mirror=True, linecolor='#888')
    valid = {'layout': layout, 'traces': [{'yaxis': 'y2', 'xaxis': 'x2'}]}
    assert_app_panel_structure(valid)
    broken = copy.deepcopy(valid)
    if escape == 'transparent-frame':
        broken['layout']['xaxis2']['linecolor'] = 'transparent'
    elif escape.endswith('frame'):
        key = {'top-frame': 'xaxis', 'bragg-frame': 'xaxis2', 'residual-frame': 'xaxis3'}[escape]
        broken['layout'][key]['mirror'] = False
    elif escape == 'first-gap':
        broken['layout']['yaxis2']['domain'][1] = 0.5
    elif escape == 'second-gap':
        broken['layout']['yaxis3']['domain'][1] = 0.3
    else:
        broken['traces'][0]['xaxis'] = 'x'
    with pytest.raises(AssertionError, match='Gate 9:'):
        assert_app_panel_structure(broken)


def test_comparison_difference_keeps_counts_per_pixel_after_plot_resize_zoom_and_reset(tmp_path):
    data = comparison_data([15, 16, 17, 18, 19], [2, 100, 4, 60, 2], [2, 35, 4, 20, 2])
    states = comparison_states(ROOT, tmp_path, data)
    assert states['resized']['height'] != states['first']['height'], (
        'The observer reached a new chart height'
    )
    assert states['zoomed']['main']['range'] != states['resized']['main']['range'], (
        'Box zoom changes the intensity span before checking both scales'
    )
    assert states['reset']['main']['range'] != states['zoomed']['main']['range'], (
        'The toolbar resets the zoomed intensity range'
    )
    mismatches = []
    for stage, axes in states.items():
        scales = []
        for axis in (axes['main'], axes['difference']):
            low, high = axis['range']
            bottom, top = axis['domain']
            scales.append((high - low) / ((top - bottom) * axes['height']))
        if scales[0] != pytest.approx(scales[1], rel=1e-6):
            mismatches.append((stage, scales))
    assert not mismatches, 'Both panes show the same counts per pixel at each interaction'
    low, high = states['first']['difference']['range']
    assert low <= min(data['difference']['y']) <= max(data['difference']['y']) <= high, (
        'The original scale shows the full appreciably disagreeing profile'
    )


def test_comparison_box_zoom_keeps_every_visible_residual_in_view(tmp_path):
    data = comparison_data([15, 16, 17, 18, 19], [2, 100, 4, 60, 2], [2, 35, 27, 20, 2])
    bounds = [15.8, 17.4]
    state = comparison_states(ROOT, tmp_path, {**data, 'zoom': bounds})['zoomed']
    assert state['x'] == bounds, 'The chart applies the selected horizontal box zoom'
    residuals = [
        y
        for x, y in zip(data['x'], data['difference']['y'], strict=True)
        if bounds[0] <= x <= bounds[1]
    ]
    low, high = state['difference']['range']
    assert low <= min(residuals) and max(residuals) <= high, (
        'Box zoom keeps the positive and negative residuals in its visible interval in view'
    )
