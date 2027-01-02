"""Open the examples as the app ships them, each in a program of its own."""

import json
from pathlib import Path
from tempfile import TemporaryDirectory

from tests.fixtures.e04_t1.example_table import LIVE, ROOT, blocks, one_block, project_rows
from tests.fixtures.e04_t1.project_actor import (
    APP_IDS,
    native_arguments,
    progress,
    project_actor_case,
    project_collection,
    run_project_cases,
)

SHIPPED = ('tests/fixtures/shipped_examples/tst_shipped_examples.qml', 'ShippedExamples')
OPENS = 'test_each_shipped_example_opens_with_filled_tables'


def shipped_example(identity):
    """What an example gives reason to expect, from its own files: its tables and its messages.

    A shipped example gives no warning. The points that the 2θ offset moves out of 0° to 180° take
    no part (ADR-0126); their number is told.
    """
    project, experiments = project_rows({'id': identity}, LIVE)
    # The project file may list its patterns in an order of its own (ADR-0150).
    order = list(
        one_block(ROOT / project['path'] / 'project.edi').find_values('_project_experiment.id')
    )
    experiments.sort(key=lambda case: order.index(case['experiment']) if order else 0)
    messages = [
        f'{case["experiment"]}: {case["angleCorrection"]["excluded"]} point(s) fall outside '
        '0° to 180° once the 2θ offset of '
        for case in experiments
        if 'angleCorrection' in case
    ]
    scan, series = bool(project['datasets']), project['series'] is not None
    measured = {
        block.name
        for block in blocks(ROOT / project['path'] / 'experiments')
        if scan or series or block.find_values('_data.intensity_meas')
    }
    return {
        'id': identity,
        'messages': messages,
        # The atoms of a Le Bail or Pawley structure are hidden (ADR-0114).
        'structures': [
            {
                'name': block.name,
                'atoms': not {'le_bail', 'pawley'}
                & set(block.find_values('_structure.calc_method')),
            }
            for block in blocks(ROOT / project['path'] / 'structures')
        ],
        'scan': scan,
        'series': series,
        # A scan lists its data files, a scan of several patterns its points.
        'listed': [Path(row['file']).stem for row in project['datasets']]
        or (
            project['series']['points'] if series else [case['experiment'] for case in experiments]
        ),
        'experiments': [
            {
                'name': case['experiment'],
                'singleCrystal': case.get('singleCrystal', False),
                # Points and the terms of a polynomial have a table each; none without rows.
                'background': case['loops'].get('background')
                and ('list' if case['scalars']['_background.type'] == 'line-segment' else 'terms'),
                'data': case['experiment'] in measured,
            }
            for case in experiments
        ],
    }


def run_shipped_examples(session, binary):
    """Open each example the app ships, from its present files, in a program of its own."""
    cases = [f'{OPENS}:{identity}' for identity in APP_IDS]
    with TemporaryDirectory(prefix='edi-shipped-examples-') as scratch:
        reference, collection = Path(scratch, 'reference'), Path(scratch, 'collection')
        reference.mkdir()
        collection.mkdir()
        project_collection(collection, list(map(project_actor_case, APP_IDS)), published=True)
        examples = [shipped_example(identity) for identity in APP_IDS]
        (reference / 'shipped.json').write_text(
            json.dumps({'ids': APP_IDS, 'examples': examples}), encoding='utf-8'
        )
        binary = native_arguments([binary])[0]
        ended = progress(session, cases)
        return run_project_cases(binary, str(reference), cases, collection, ended, SHIPPED)
