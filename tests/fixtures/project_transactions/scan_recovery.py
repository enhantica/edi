"""Independent scan template and selected result for recovery in both hosts."""

import csv

from tests.fixtures.c13_t6_background.project import materialize


def recovery_scan(root):
    row = {
        'project': 'pd-neut-cwl-linear',
        'type': 'polynomial',
        'origin': 40.0,
        'coefficients': [4.0, 1.0],
    }
    t = range(-4, 5)
    noise = [1, -2, 1, 0, 0, 0, 1, -2, 1]
    near = [1 + 1e-9 * point for point in t]
    materialize(
        root,
        row,
        [40 * (1 + point) for point in near],
        [5 + 2 * point + error for point, error in zip(near, noise, strict=True)],
        free=[0, 1],
    )
    scan = root / 'scan'
    scan.mkdir()
    bank = root / 'experiments/experiment.edi'
    text = bank.read_text()
    (scan / 'p1.xy').write_text(text.split('_data.intensity_meas_su\n', 1)[1])
    (scan / 'p0.xy').write_text(
        ''.join(
            f'{40 + 5 * point} {5 + point / 4 + error} 1\n'
            for point, error in zip(t, noise, strict=True)
        )
    )
    bank.write_text(text.replace('1 0 4()', '1 0 3.75(12)'))
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace('_fitting_mode.type single', '_fitting_mode.type sequential')
        + '\n_sequential_fit.data_dir scan\n_sequential_fit.file_pattern "p?.xy"\n'
        '_sequential_fit.template_file p0.xy\n'
        '\nloop_\n_fit_parameter.id\n_fit_parameter.start_value\n'
        '_fit_parameter.start_uncertainty\nexperiment.background.1 2.5 0.0625\n'
    )
    with (root / 'analysis/results.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerows([
            [
                'file_path',
                'fit_result.reduced_chi_square',
                'fit_result.success',
                'fit_result.iterations',
                'experiment.background.1.coef',
                'experiment.background.1.coef.uncertainty',
                'experiment.background.2.coef',
                'experiment.background.2.coef.uncertainty',
                'start.experiment.background.1.coef',
            ],
            ['scan/p0.xy', 1.7, 'True', 1, 13, 0.375, 2, 1.4, 5.5],
            ['scan/p1.xy', 1.7, 'True', 1, 17, 0.25, 2, 1.4, 13],
        ])
    return root
