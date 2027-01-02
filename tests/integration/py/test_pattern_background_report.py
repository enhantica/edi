"""Execute the actual report consumer against the owner-defined stroke contract."""

import json
import subprocess
from pathlib import Path

import pytest

from tests.fixtures.native_ui_script.report_projection import browser_model, complete_schema
from tests.fixtures.node_runtime import NODE_SECONDS, environment_node

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize('kind', ['background', 'structure'])
def test_report_background_dash_and_solid_structure_outline(kind, tmp_path):
    fixture = ROOT / 'tests/fixtures/pattern_styles/observe_report.cjs'
    authored = json.loads(
        subprocess.check_output(
            [
                str(environment_node()),
                str(fixture),
                str(ROOT / 'data/report/report.js'),
                '--model',
            ],
            text=True,
        )
    )
    document = complete_schema(authored)
    document['structures'] = []
    data = tmp_path / 'delivered.json'
    data.write_text(json.dumps(browser_model(document)))
    observed = subprocess.run(
        [
            str(environment_node()),
            str(ROOT / 'tests/fixtures/pattern_styles/observe_report.cjs'),
            str(ROOT / 'data/report/report.js'),
            str(data),
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=NODE_SECONDS,
    )
    assert observed.returncode == 0, (
        'The complete report script must execute its real chart consumer'
    )
    result = json.loads(observed.stdout)
    assert result['layout']['showlegend'], 'The observed actual report includes its Plotly legend'
    trace = result['traces'][0 if kind == 'background' else 1]
    assert trace['line'].get('dash', 'solid') == ('dash' if kind == 'background' else 'solid'), (
        'The actual report and its automatic legend draw a dashed background and solid structure'
    )
    assert trace['line']['color'] == ('#8a8a8a' if kind == 'background' else '#d26e3c'), (
        'Stroke changes preserve the independently supplied role colour'
    )
