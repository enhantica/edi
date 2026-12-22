# SPDX-License-Identifier: BSD-3-Clause
"""Public page IDs and feature rows from the task packet."""

import json
import sys

import jupytext
import nbformat
from jupyter_client import AsyncKernelManager
from nbclient import NotebookClient

LAB6 = 'pd-neut-cwl_LaB6_combined'
YAP = 'pd-neut-cwl_YAP-Al2O3_combined'
SILICON = 'pd-neut-tof_Si_combined'
TOF_SHAPES = 'pd-neut-tof_peak-shapes'
XRAY = 'pd-xray-cwl_PbSO4-LiF_combined'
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
        'Asymmetry (anglesite)',
        'Absorption (lithium fluoride)',
    },
    MAGNETIC: {'Order', 'Propagation vectors'},
    STUDY: {'Phases', 'Patterns'},
}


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
