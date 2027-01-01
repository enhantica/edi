"""Use the independently frozen roughness specimens from the linked crysta source."""

import csv
import json
import os
import re
import subprocess
import sys
from contextlib import contextmanager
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

root, case, route, alternate, edge_noise = sys.argv[1:]
if case == 'signed':
    from tests.fixtures.surface_roughness.specimens import write_negative_project

    write_negative_project(Path(root), route=route)
    print('{}')
elif case in {'rounding-sign', 'rounding-second-line', 'rounding-hides-line'}:
    from tests.fixtures.surface_roughness.specimens import write_rounding_crossing

    witness = write_rounding_crossing(
        Path(root), second_line=case == 'rounding-second-line',
        hides_line=case == 'rounding-hides-line', mode=route,
        edge_noise=float(edge_noise),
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
    # `one-bank` is a joint project whose first bank a test fits alone.
    authored = 'joint' if route in {'independent', 'one-bank'} else route
    # A fit that frees the coefficient gives it an uncertainty, and a save rounds to that; a fixed
    # value keeps the digits it was given. Only a joint fit shares the noise with a second bank:
    # with as much of it, a bank fitted alone would be rounded one digit earlier.
    edge_noise = 0 if case == 'rounding-second-line' else 1.0 if route == 'joint' else 0.1
    run = subprocess.run(
        [sys.executable, '-c', STAGE, str(root), case, authored, str(alternate), str(edge_noise)],
        cwd=source,
        env={**os.environ, 'OPENBLAS_NUM_THREADS': '1', 'OMP_NUM_THREADS': '1'},
        text=True,
        capture_output=True,
        check=False,
        timeout=20,
    )
    assert run.returncode == 0, 'The independent powder authoring script succeeds: ' + run.stderr
    if route == 'independent':
        _separate_reference_structure(root)
    if case == 'rounding-second-line':
        bank = root / 'experiments/bank.edi'
        _keep_fitted_uncertainty(bank)
        _exclude_the_first_line(bank, json.loads(run.stdout))
    return json.loads(run.stdout)


def _keep_fitted_uncertainty(bank):
    # This project is saved without a fit: its coefficient is free and brings the uncertainty of
    # an earlier fit, 0.000042, and a save rounds to that.
    text = bank.read_text()
    given = '_surface_roughness.pitschke_a 0.69296455\n'
    assert text.count(given) == 1, 'The second-line specimen gives its coefficient once'
    bank.write_text(text.replace(given, given.replace('\n', '(4200)\n')))


def _exclude_the_first_line(bank, angles):
    # One warning per experiment names its lowest negative reflection (crysta's ADR on surface
    # roughness), and the first line is negative from the start. Only without it can a save turn
    # a reflection negative that is the lowest.
    start, end = 50, 70
    assert start < angles['originalAngle'] < end < angles['angle'], 'Only the first line goes'
    text = bank.read_text()
    columns = ''.join(f'_excluded_region.{name}\n' for name in ('id', 'start', 'end'))
    bank.write_text(
        text.replace('_background.type', f'loop_\n{columns}1 {start} {end}\n_background.type', 1)
    )


def _separate_reference_structure(root):
    # An independent fit refuses experiments that share a structure.
    structure = (root / 'structures/alpha.edi').read_text()
    assert structure.count('data_alpha\n') == 1, 'The authored joint specimen names one structure'
    (root / 'structures/beta.edi').write_text(structure.replace('data_alpha\n', 'data_beta\n'))
    bank = root / 'experiments/reference.edi'
    text = bank.read_text()
    assert text.count('\nalpha 1\n') == 1, 'The second bank links that structure once'
    bank.write_text(text.replace('\nalpha 1\n', '\nbeta 1\n'))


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
DATASET_HANDOFF = {}
PATTERN_CHECKPOINTS = {}
FIT_RECORD_FILES = ('results.csv', 'results_experiments.csv')
SCAN_LEDGER_FILES = (*FIT_RECORD_FILES, 'results-provenance.csv')
for route in ('sequential', 'joint-series'):
    for signed_point in (1, 2):
        FIT_SPECIMENS[f'scan-{route}-{signed_point}'] = ('mixed-outcome', route, signed_point)
    FIT_SPECIMENS[f'legacy-{route}'] = ('legacy-factors', route, False)
FIT_SPECIMENS['series'] = ('parametric-factors', 'single', False)
FIT_SPECIMENS['historical-report'] = ('mixed-outcome', 'sequential', 2)
FIT_SPECIMENS['signed-patterns-off'] = ('mixed-outcome', 'sequential', 0)
FIT_SPECIMENS['nonround-joint'] = ('mixed-outcome', 'joint-series', 0)
NOTE_WITNESSES = {'noted-missing-companion', 'capitalised-companion-note'}
PATTERN_RUNS = NOTE_WITNESSES | {'signed-scan', 'nonround-joint', 'signed-patterns-off'}
for command in ('module', 'standalone'):
    name = f'signed-patterns-off-{command}'
    FIT_SPECIMENS[name] = FIT_SPECIMENS['signed-patterns-off']
    PATTERN_RUNS.add(name)
for folder in NOTE_WITNESSES:
    FIT_SPECIMENS[folder] = ('mixed-outcome', 'joint-series', 1)
FIT_SPECIMENS.update({
    'independent': ('rounding-hides-line', 'independent', False),
    'joint': ('rounding-hides-line', 'joint', False),
    'dataset-then-project': ('mixed-outcome', 'sequential', 0),
    'ordinary': ('rounding-hides-line', 'single', False),
    'other-program-failed': ('signed', 'single', False),
    'fit-then-declare-scan': ('rounding-hides-line', 'single', False),
    'refused-single': ('rounding-sign', 'single', False),
    'refused-joint': ('rounding-sign', 'joint', False),
    'project-fit': ('signed', 'single', False),
    'named-single': ('rounding-hides-line', 'one-bank', False),
    'scan-fit': ('signed', 'sequential', False),
    'mixed': ('mixed-outcome', 'sequential', 1),
    'live': ('mixed-outcome', 'sequential', 1),
    'masked': ('signed', 'single', False),
    'rounded': ('rounding-hides-line', 'single', False),
})


def pattern_specimen(root):
    case, route, alternate = FIT_SPECIMENS[root.name]
    specimen(root, case, route=route, alternate=alternate)
    if root.name in NOTE_WITNESSES:
        scan = root / 'experiments/scan'
        (scan / 'negative-01.xye').write_bytes((scan / 'negative-02.xye').read_bytes())
    if root.name == 'capitalised-companion-note':
        _upper_extension(scan / 'positive-01.xye')
        _upper_extension(scan / 'positive-02.xye')


def narrow_peak_range(root):
    bank = root / 'experiments/bank.edi'
    text, wide = bank.read_text(), '_peak_profile.cutoff_widths 5'
    assert text.count(wide) == 1, 'The specimen states its peak range once'
    bank.write_text(text.replace(wide, '_peak_profile.cutoff_widths 2'))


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
    companion = scan / (
        'positive-02.XYE' if root.name == 'capitalised-companion-note' else 'positive-02.xye'
    )
    if stage == 'signed-first':
        with TemporaryDirectory(prefix='signed-scan-reference-') as scratch:
            reference = Path(scratch) / 'signed'
            specimen(reference, 'signed', route='sequential')
            first = 'negative-01.xye'
            (scan / first).write_bytes((reference / 'experiments/scan' / first).read_bytes())
    elif stage == 'missing':
        companion.unlink()
    elif stage == 'no-signal':
        samples = np.loadtxt(companion)
        samples[:, 1] = 0
        np.savetxt(companion, samples, fmt='%.12g')
    else:
        raise ValueError(f'unknown pattern fixture stage: {stage}')


def register_dataset_handoff(root):
    assert root.name == 'dataset-then-project', 'Only the named GUI fit handoff uses this recipe'
    with TemporaryDirectory(prefix='dataset-fit-reference-') as scratch:
        expected = Path(scratch) / 'source'
        specimen(expected, 'mixed-outcome', route='sequential', alternate=0)
        files = sorted((expected / 'experiments/scan').glob('*.xye'))
        assert {file.name for file in files} == {'negative-01.xye', 'negative-02.xye'}, (
            'The ordinary fit handoff has precisely the two authored scan inputs'
        )
        for path in files:
            assert path.read_bytes() == (root / path.relative_to(expected)).read_bytes(), (
                'Fitting the selected dataset did not replace an independent scan input'
            )
    run = json.loads((root / 'analysis/scan-run.json').read_text())
    assert Path(run['single_file']).name == 'negative-02.xye', (
        'The GUI previously published the fitted dataset as the owner of the recorded fit'
    )
    record = (root / 'analysis/analysis.edi').read_text(encoding='utf-8')
    block = gemmi.cif.read_string('data_analysis\n' + record).sole_block()
    message = gemmi.cif.as_string(block.find_value('_fit_result.message'))
    assert message.endswith('(negative-02.xye)'), (
        'The GUI saved the name alongside the actual Single outcome'
    )
    generated_project(Path(__file__).resolve())['DATASET_HANDOFF'][root.name] = {
        file.relative_to(root).as_posix(): file.read_bytes()
        for file in root.rglob('*')
        if file.is_file()
    }


def project_files(name):
    """Regenerate the exact reference bytes for the fit admission registry."""
    if name in DATASET_HANDOFF:
        return DATASET_HANDOFF[name]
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
            if name == 'masked':
                narrow_peak_range(root)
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


@contextmanager
def register_rounded_fit_record(root):
    registered = generated_project(Path(__file__).resolve())['PATTERN_CHECKPOINTS']
    held = {
        f'analysis/{name}': (root / 'analysis' / name).read_bytes() for name in FIT_RECORD_FILES
    }
    registered[root.name] = (held, None)
    try:
        yield
    finally:
        del registered[root.name]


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
