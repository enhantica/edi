"""Use the independently frozen roughness specimens from the linked crysta source."""

import csv
import json
import os
import re
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

import gemmi
import numpy as np

from tests.conftest import crysta_reference_source
from tools.testing.fit_policy import generated_project

STAGE = """
import csv
import json
import sys
from pathlib import Path

from tests.fixtures.surface_roughness.specimens import FIXTURE, write_fit

root, case, route, alternate = sys.argv[1:]
if case == 'signed':
    from tests.fixtures.surface_roughness.specimens import write_negative_project

    write_negative_project(Path(root), route=route)
    print('{}')
elif case in {'rounding-sign', 'rounding-second-line', 'rounding-hides-line'}:
    from tests.fixtures.surface_roughness.specimens import write_rounding_crossing

    witness = write_rounding_crossing(
        Path(root), second_line=case == 'rounding-second-line',
        hides_line=case == 'rounding-hides-line', mode=route,
    )
    print(json.dumps(witness))
elif case in {'legacy-factors', 'parametric-factors'}:
    from tests.fixtures.surface_roughness.specimens import (
        stage_legacy_scan_factors, stage_parametric_roughness_series, write_mixed_outcome_scan,
    )

    if case == 'parametric-factors':
        held = stage_parametric_roughness_series(Path(root))
    else:
        write_mixed_outcome_scan(Path(root), route=route, signed_point=1)
        held = stage_legacy_scan_factors(Path(root))
    print(json.dumps(held))
elif case == 'mixed-outcome':
    from tests.fixtures.surface_roughness.specimens import write_mixed_outcome_scan

    write_mixed_outcome_scan(Path(root), route=route, signed_point=int(alternate))
    print('{}')
else:
    reference = json.loads((FIXTURE / 'fit_reference.json').read_text())[case]
    write_fit(Path(root), case, reference, route=route, alternate=alternate == 'True')
    print(json.dumps(reference))
"""


def specimen(root, case, *, route='single', alternate=False):
    source = crysta_reference_source()
    assert (source / 'tests/fixtures/surface_roughness/fit_reference.json').is_file(), (
        'The linked crysta source must carry the independently frozen powder specimens'
    )
    run = subprocess.run(
        [sys.executable, '-c', STAGE, str(root), case, route, str(alternate)],
        cwd=source,
        env={**os.environ, 'OPENBLAS_NUM_THREADS': '1', 'OMP_NUM_THREADS': '1'},
        text=True,
        capture_output=True,
        check=False,
        timeout=20,
    )
    assert run.returncode == 0, 'The independent powder authoring script succeeds: ' + run.stderr
    return json.loads(run.stdout)


FIT_SPECIMENS = {
    'overlap-single': ('overlap', 'single', True),
    'overlap-joint': ('overlap', 'joint', True),
    'switch-pitschke': ('pitschke', 'single', False),
    'switch-suortti': ('suortti', 'single', False),
    'switch-smooth_free': ('smooth_free', 'single', False),
    'smooth': ('smooth', 'single', False),
    'signed': ('signed', 'single', False),
    'module': ('signed', 'single', False),
    'standalone': ('signed', 'single', False),
    'module-human': ('signed', 'single', False),
    'standalone-human': ('signed', 'single', False),
    'rounded-single': ('rounding-sign', 'single', False),
    'rounded-joint': ('rounding-sign', 'joint', False),
    'signed-scan': ('signed', 'sequential', False),
}


SCAN_GAPS = {}
PATTERN_CHECKPOINTS = {}
SCAN_LEDGER_FILES = ('results.csv', 'results_experiments.csv', 'results-provenance.csv')
for route in ('sequential', 'joint-series'):
    for signed_point in (1, 2):
        FIT_SPECIMENS[f'scan-{route}-{signed_point}'] = ('mixed-outcome', route, signed_point)
    FIT_SPECIMENS[f'legacy-{route}'] = ('legacy-factors', route, False)
FIT_SPECIMENS['series'] = ('parametric-factors', 'single', False)
FIT_SPECIMENS['historical-report'] = ('mixed-outcome', 'sequential', 2)
FIT_SPECIMENS['nonround-joint'] = ('mixed-outcome', 'joint-series', 0)
PATTERN_SINGLE = ('previous-pass', 'blocked-removal', 'empty-directory', 'refused-fit-row')
PATTERN_JOINT = (
    'notes-only',
    'missing-companion',
    'missing-with-history',
    'adapter-missing-with-history',
    'inaccessible-patterns',
    'noted-missing-companion',
    'capitalised-companion-note',
    'colliding-pattern-names',
)
PATTERN_RUNS = {
    *PATTERN_SINGLE,
    *PATTERN_JOINT,
    'signed-scan',
    'nonround-joint',
    'retry-retirement',
    'continue-retirement',
    'engine-pattern-handoff',
    'iteration-limit',
}
for folder in PATTERN_RUNS - {'signed-scan'}:
    route = 'joint-series' if folder in {*PATTERN_JOINT, 'nonround-joint'} else 'sequential'
    FIT_SPECIMENS[folder] = (
        'mixed-outcome',
        route,
        int(folder in {*PATTERN_SINGLE, *PATTERN_JOINT}),
    )
FIT_SPECIMENS.update({
    'independent': ('rounding-hides-line', 'joint', False),
    'joint': ('rounding-hides-line', 'joint', False),
    'fit-then-declare-scan': ('rounding-hides-line', 'single', False),
    'refused-single': ('rounding-sign', 'single', False),
    'refused-joint': ('rounding-sign', 'joint', False),
    'project-fit': ('signed', 'single', False),
    'scan-fit': ('signed', 'sequential', False),
})


def pattern_specimen(root):
    case, route, alternate = FIT_SPECIMENS[root.name]
    specimen(root, case, route=route, alternate=alternate)
    if root.name not in {*PATTERN_SINGLE, *PATTERN_JOINT}:
        return
    scan = root / 'experiments/scan'
    (scan / 'negative-01.xye').write_bytes((scan / 'negative-02.xye').read_bytes())
    if root.name in {'adapter-missing-with-history', 'capitalised-companion-note'}:
        _upper_extension(scan / 'positive-01.xye')
    if root.name == 'capitalised-companion-note':
        _upper_extension(scan / 'positive-02.xye')
    if root.name == 'colliding-pattern-names':
        for name in ('negative', 'positive'):
            for index, suffix in [(1, 'xy'), (2, 'xye')]:
                (scan / f'{name}-{index:02}.xye').rename(scan / f'{name}-point.{suffix}')
        analysis = root / 'analysis/analysis.edi'
        text = analysis.read_text().replace('negative-*.xye', 'negative-*')
        text = text.replace('positive-*.xye', 'positive-*')
        analysis.write_text(text.replace('negative-01.xye', 'negative-point.xy'))


def _upper_extension(old):
    capitalised = old.with_suffix('.XYE')
    temporary = old.with_suffix('.case-change')
    old.rename(temporary)
    temporary.rename(capitalised)
    assert capitalised.name in {path.name for path in old.parent.iterdir()}, (
        'The directory listing preserves the admitted upper-case extension'
    )


def alter_pattern_input(root, stage):
    scan = root / 'experiments/scan'
    data = scan / 'negative-02.xye'
    companion = scan / (
        'positive-02.XYE' if root.name == 'capitalised-companion-note' else 'positive-02.xye'
    )
    if stage == 'collision-gap':
        (scan / 'positive-point.xy').unlink()
    elif stage == 'missing':
        companion.unlink()
    elif stage == 'no-signal':
        samples = np.loadtxt(companion)
        samples[:, 1] = 0
        np.savetxt(companion, samples, fmt='%.12g')
    elif stage == 'masked':
        samples = np.loadtxt(data)
        samples[:, 0] += 78.5 - (samples[0, 0] + samples[-1, 0]) / 2
        assert np.min(samples[:, 0]) > 75 and np.max(samples[:, 0]) < 82, (
            'Every replacement observation lies inside the independently set exclusion'
        )
        np.savetxt(data, samples, fmt='%.12g')
    elif stage == 'signed':
        with TemporaryDirectory(prefix='signed-pattern-input-') as scratch:
            signed = Path(scratch) / 'signed'
            specimen(signed, 'signed', route='sequential')
            data.write_bytes((signed / 'experiments/scan/negative-02.xye').read_bytes())
    else:
        raise ValueError(f'unknown pattern fixture stage: {stage}')


def project_files(name):
    """Regenerate the exact reference bytes for the fit admission registry."""
    continuation = name.endswith(('-cli-resume', '-python-resume'))
    start = name.rsplit('-', 2)[0] if continuation else name
    recipe = FIT_SPECIMENS.get(start)
    if recipe is None or (continuation and name not in SCAN_GAPS):
        return {}
    case, route, alternate = recipe
    with TemporaryDirectory(prefix='roughness-fit-reference-') as scratch:
        root = Path(scratch) / name
        checkpoint, stage = PATTERN_CHECKPOINTS.get(name, ({}, None))
        if name in PATTERN_RUNS:
            pattern_specimen(root)
            if stage is not None:
                alter_pattern_input(root, stage)
        else:
            specimen(root, case, route=route, alternate=alternate)
        reference = {
            path.relative_to(root).as_posix(): path.read_bytes()
            for path in root.rglob('*')
            if path.is_file()
        }
        if continuation:
            reference.update(SCAN_GAPS[name])
        reference.update(checkpoint)
        return reference


def stage_scan_gap(source, destination, missing):
    # Recreate the independently registered start and carry only the scan
    # tables that the real first pass just wrote. Admission checks every
    # scientific input and the exact retained table bytes.
    case, route, alternate = FIT_SPECIMENS[source.name]
    specimen(destination, case, route=route, alternate=alternate)
    for name in SCAN_LEDGER_FILES:
        previous = source / 'analysis' / name
        if previous.is_file():
            (destination / 'analysis' / name).write_bytes(previous.read_bytes())
    remove_result_point(destination, missing)
    generated_project(Path(__file__).resolve())['SCAN_GAPS'][destination.name] = {
        f'analysis/{name}': (destination / 'analysis' / name).read_bytes()
        for name in SCAN_LEDGER_FILES
        if (destination / 'analysis' / name).is_file()
    }


def register_pattern_checkpoint(root, patterns=(), *, stage=None):
    # Fit admission still checks the independently authored start in full.
    # This one resumed folder additionally holds the known result tables and
    # the exact outputs of its first real pass.
    assert root.name in PATTERN_RUNS, 'Only the named scan recipes may carry these fitted outputs'
    registered = generated_project(Path(__file__).resolve())['PATTERN_CHECKPOINTS']
    held = {
        f'analysis/{name}': (root / 'analysis' / name).read_bytes()
        for name in (*SCAN_LEDGER_FILES, 'scan-notes.csv')
        if (root / 'analysis' / name).is_file()
    }
    held.update({path.relative_to(root).as_posix(): path.read_bytes() for path in patterns})
    registered[root.name] = (held, stage)


def coefficient(project, name='bank', *, letter='a'):
    experiment = project.experiments[name]
    return getattr(experiment.surface_roughness, f'{experiment.surface_roughness_type}_{letter}')


def file_coefficient(root):

    block = gemmi.cif.read_file(str(root / 'experiments/bank.edi')).sole_block()
    return gemmi.cif.as_number(block.find_value('_surface_roughness.pitschke_a'))


def standalone_command():
    root = Path(__file__).resolve().parents[3]
    candidates = [
        os.environ.get('EDI_CLI_EXECUTABLE'),
        root / 'build/ci-consumer/cli/easydiffraction',
        root / 'build/ci/cli/easydiffraction',
    ]
    binary = next((str(path) for path in candidates if path and Path(path).is_file()), None)
    assert binary is not None, 'The signed fit must reach the built standalone easydiffraction'
    return [binary]


PHYSICAL_REASON = re.compile(
    r'not[ _-]?physical|non[ _-]?physical|negative[ _-]+(?:surface[ _-]+)?roughness|'
    r'roughness.{0,50}negative',
    re.IGNORECASE,
)


def check_refused_handoff(receipt, path):
    assert PHYSICAL_REASON.search(receipt), (
        'A refused export gives the physical reason to the caller: ' + receipt
    )
    assert not path.exists(), 'Refusing a physical result leaves no apparently usable export'


def remove_result_point(root, early):
    for name in ('results.csv', 'results_experiments.csv', 'results-provenance.csv'):
        path = root / 'analysis' / name
        if not path.is_file():
            continue
        with path.open(newline='') as stream:
            header, *rows = csv.reader(stream)
        with path.open('w', newline='') as stream:
            csv.writer(stream, lineterminator='\n').writerows([
                header,
                *(row for row in rows if row and row[0] != early),
            ])
