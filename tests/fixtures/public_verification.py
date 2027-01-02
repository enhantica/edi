# SPDX-License-Identifier: BSD-3-Clause
"""Public page IDs and feature rows from the task packet."""

import json
import subprocess
import sys

import jupytext
import nbformat
import numpy as np
from jupyter_client import AsyncKernelManager
from nbclient import NotebookClient

from tests.fixtures.node_runtime import NODE_SECONDS

LAB6 = 'pd-neut-cwl_LaB6_combined'
YAP = 'pd-neut-cwl_YAP-Al2O3_combined'
SILICON = 'pd-neut-tof_Si_combined'
TOF_SHAPES = 'pd-neut-tof_peak-shapes'
XRAY = 'pd-xray-cwl'
MAGNETIC = 'pd-neut-cwl_CeB6_two-k'
STUDY = 'pd-neut-tof-xray-cwl_SrCo2Fe16O27_study'
FEATURES = {
    LAB6: {
        'Peak shape',
        'Asymmetry',
        'Preferred orientation',
        'Absorption',
        'Isotope',
        'Displacements',
    },
    YAP: {'Phases', 'Asymmetry', 'Tied displacements'},
    SILICON: {'Peak shape', 'Size', 'Strain', 'Excluded regions'},
    TOF_SHAPES: {'Ferrite', 'Silicon'},
    XRAY: {
        'Form factors',
        'Dispersion',
        'Wavelengths',
        'Polarization',
        'Asymmetry',
        'Absorption',
    },
    MAGNETIC: {'Order', 'Propagation vectors'},
    STUDY: {'Phases', 'Patterns'},
}


def assert_calculation_grid(experiment, reference_axis):
    np.testing.assert_allclose(
        experiment.data.axis(),
        reference_axis,
        rtol=0,
        atol=1e-9,
        err_msg='The experiment calculates on the independently archived reference grid',
    )
    np.testing.assert_array_equal(
        experiment.data.intensity_meas,
        np.zeros_like(reference_axis),
        err_msg='The reference grid must leave measured intensities empty',
    )


def public_verification_source(root, case):
    folder = root / 'docs/user/verification'
    if case == XRAY:
        matches = list(folder.glob(f'{case}_*.py'))
        assert len(matches) == 1, 'The X-ray feature group has one public notebook source'
        return matches[0]
    return folder / f'{case}.py'


def run_verification_notebook(source, root, prelude, witness):
    """Run the original documentation cells and collect one JSON witness in their kernel."""
    notebook = jupytext.read(source)
    notebook.cells.insert(0, nbformat.v4.new_code_cell(prelude))
    notebook.cells.append(
        nbformat.v4.new_code_cell(
            'import json as witness_json\n'
            "print('VERIFICATION_WITNESS ' + witness_json.dumps("
            f'{witness}, default=lambda value: value.tolist()))'
        )
    )
    manager = AsyncKernelManager(kernel_name='python3')
    manager.kernel_spec.argv[0] = sys.executable
    NotebookClient(
        notebook, km=manager, timeout=60, resources={'metadata': {'path': str(root)}}
    ).execute()
    result = ''.join(output.get('text', '') for output in notebook.cells[-1].outputs)
    prefix = 'VERIFICATION_WITNESS '
    reports = [line[len(prefix) :] for line in result.splitlines() if line.startswith(prefix)]
    assert len(reports) == 1, (
        'The documentation notebook returns its executed verification witness'
    )
    return json.loads(reports[0])


def comparison_data(x, reference, candidate):
    return {
        'x': list(x),
        'reference': {'name': 'Independent calculation', 'y': list(reference)},
        'candidate': {'name': 'EasyDiffraction', 'y': list(candidate)},
        'difference': {
            'name': 'Difference',
            'y': [ours - theirs for ours, theirs in zip(candidate, reference, strict=True)],
        },
    }


def comparison_states(root, tmp_path, data):
    input_file = tmp_path / 'comparison.json'
    input_file.write_text(json.dumps(data))
    result = subprocess.run(
        [
            'node',
            str(root / 'tests/fixtures/tutorial_cases/observe_comparison.cjs'),
            str(root / 'data/report/report.js'),
            str(input_file),
        ],
        text=True,
        capture_output=True,
        check=False,
        timeout=NODE_SECONDS,
    )
    assert result.returncode == 0, (
        'Observe the delivered Plotly chart and Reset button: ' + result.stderr
    )
    return json.loads(result.stdout)
