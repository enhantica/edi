"""Check joint fit CSV statistics against a closed-form, two-bank TOF fit.

Run this file directly with the Python interpreter for an existing Edi build.
The project is synthetic, so this standalone check needs no fitting corpus.
"""

import csv
import math
import os
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def _write_project(root, observations):
    (root / 'structures').mkdir()
    (root / 'experiments').mkdir()
    (root / 'analysis').mkdir()
    (root / 'project.edi').write_text('_edi.schema_version 3\n')
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type joint\n'
    )
    (root / 'structures/crystal.edi').write_text(
        """data_crystal
_edi.schema_version 3
_cell.length_a 3
_cell.length_b 3
_cell.length_c 3
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m 'P 1'
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.wyckoff_letter
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Si1 Si 0 0 0 a 1 0 Biso
"""
    )
    # The TOF grid has d above 5 Å, beyond the crystal's largest spacing of 3 Å.
    # Each bank therefore fits only its constant background, the mean of its observations.
    for bank, observed in observations.items():
        (root / f'experiments/{bank}.edi').write_text(
            f"""data_{bank}
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode 'time-of-flight'
_peak.type tof-pseudo-voigt
_peak.broad_gauss_sigma_0 1
_peak.broad_gauss_sigma_1 0
_peak.broad_gauss_sigma_2 1
_peak.broad_lorentz_gamma_0 1
_peak.broad_lorentz_gamma_1 0
_peak.broad_lorentz_gamma_2 0
_peak.cutoff_fwhm 5
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.setup_twotheta_bank 90
_background.type polynomial
_background.origin 5001
loop_
_background.id
_background.order
_background.coef
c0 0 5()
loop_
_linked_structure.structure_id
_linked_structure.scale
crystal 1
loop_
_data.time_of_flight
_data.intensity_meas
_data.intensity_meas_su
"""
            + ''.join(f'{tof} {value} 1\n' for tof, value in enumerate(observed, start=5001))
        )


def check_joint_fit_csv(tmp_path):
    # Every observation participates, with unit uncertainty and no excluded region.
    observations = {'east': (8, 8, 12, 12), 'west': (17, 17, 23, 23)}
    _write_project(tmp_path, observations)
    result = subprocess.run(
        [
            sys.executable,
            '-m',
            'edi',
            'fit',
            str(tmp_path),
            '--threads',
            '2',
            '--report',
            'machine',
            '--verbosity',
            'compact',
        ],
        env={**os.environ, 'OMP_NUM_THREADS': '2'},
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert result.returncode == 0, 'The synthetic two-bank fit succeeds: ' + result.stderr
    report = dict(line.split('=', 1) for line in result.stdout.splitlines() if '=' in line)
    assert (report['n_points_fitted'], report['n_free']) == ('8', '2'), (
        'The fit uses every observation and fits one constant per bank'
    )
    # Unit weights give chi-square 16 + 36, sum of squared observations 2052,
    # and residual and observed absolute sums 20 and 120.
    expected_rwp = math.sqrt(52 / 2052)
    assert math.isclose(float(report['rwp']), expected_rwp, rel_tol=1e-6), (
        'The reported joint Rwp agrees with the constant-background least-squares solution'
    )

    with (tmp_path / 'analysis/results.csv').open(newline='') as source:
        pooled = list(csv.DictReader(source))
    with (tmp_path / 'analysis/results_experiments.csv').open(newline='') as source:
        banks = list(csv.DictReader(source))
    assert [row['point'] for row in pooled] == ['fit'], 'The joint fit writes one result row'
    assert sorted((row['point'], row['experiment']) for row in banks) == [
        ('fit', 'east'),
        ('fit', 'west'),
    ], 'The fit writes one statistics row for each of its two banks'
    statistics = {key: float(pooled[0]['fit_result.' + key]) for key in ('r_p', 'r_wp', 'r_exp')}
    for row in banks:
        for key in ('n_data_points', 'chi_square'):
            statistics[f'{row["experiment"]}.{key}'] = float(row['fit_result.' + key])
    expected = {
        'r_p': 20 / 120,
        'r_wp': expected_rwp,
        'r_exp': math.sqrt((8 - 2) / 2052),
        'east.n_data_points': 4,
        'east.chi_square': 16,
        'west.n_data_points': 4,
        'west.chi_square': 36,
    }
    incorrect = {
        key: (statistics[key], value)
        for key, value in expected.items()
        if not math.isclose(statistics[key], value, rel_tol=5e-6)
    }
    assert not incorrect, f'Joint fit CSV statistics (actual, expected): {incorrect}'


if __name__ == '__main__':
    with TemporaryDirectory(prefix='edi-joint-fit-record-') as scratch:
        check_joint_fit_csv(Path(scratch))
