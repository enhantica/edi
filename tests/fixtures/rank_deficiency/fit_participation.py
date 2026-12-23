"""Two independent line-segment endpoints observed in the constant tails."""

import shutil
from pathlib import Path
from tempfile import TemporaryDirectory

CASES = {'held-endpoint', 'fitted-endpoint', 'scan-endpoint'}


def materialize(root, case):
    fixture = Path(__file__).parents[1] / 'loop_parameter_ids/line-segment'
    shutil.copytree(fixture, root)
    bank = root / 'experiments/bank.edi'
    model = bank.read_text().split('_background.type', 1)[0].replace('phase 0.7', 'phase 0')
    fitted = case == 'fitted-endpoint'
    # Below pA and above pB the two tails depend on only their own endpoint.
    # Every observation equals that endpoint, giving zero residual variance.
    coords = [4, 5, 6, 7] if fitted else [40, 42, 44, 46]
    points = ''.join(f'{x} 4 1\n' for x in coords)
    coefficients = 'pA 10.011 4()\npB 30 4\n' if fitted else 'pA 10.011 7.00(25)\npB 30 4()\n'
    bank.write_text(
        model + '_background.type line-segment\nloop_\n_background.id\n'
        '_background.position\n_background.intensity\n'
        + coefficients
        + '\nloop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
        + points
    )
    if case == 'scan-endpoint':
        (root / 'scan').mkdir()
        (root / 'scan/one.xy').write_text(points)
        settings = root / 'analysis/analysis.edi'
        settings.write_text(
            settings.read_text()
            + '\n_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.xy\n'
            '_sequential_fit.template_file one.xy\n'
        )
    return root


def project_files(case):
    if case not in CASES:
        return {}
    with TemporaryDirectory() as work:
        root = materialize(Path(work) / case, case)
        return {
            p.relative_to(root).as_posix(): p.read_bytes() for p in root.rglob('*') if p.is_file()
        }
