"""Authored stage budget, rank-deficiency and optional-start witnesses."""

import re
from functools import cache

from tests.fixtures.assistant_sequence.determined_terms import project_files as synthetic_files
from tests.fixtures.assistant_sequence.sequence_rule_projects import source_files, write_files

TWIN_SCALE = 'experiment.linked_structures[lbco_twin].scale'
MICROSTRAIN = 'experiment.microstructure_strain_coefficient[LaMnO3].S040'
ASYMMETRY = 'experiments[d1a].instrument_profile.asym_bb_a0'
STAGE_CEILING = 100
RAISED_BUDGET = 140


@cache
def project_files(variant):
    match variant:
        case 'default-budget' | 'small-budget-1' | 'small-budget-2':
            files = dict(synthetic_files('release'))
            if variant != 'default-budget':
                analysis = 'analysis/analysis.edi'
                files[analysis] += f'\n_minimizer.max_iterations {variant[-1]}\n'.encode()
        case 'stage-ceiling' | 'raised-budget':
            # The published D20 2 K pattern is unchanged. The documented Shift/s.u.
            # stop and the ladder expose the long magnetic tail with this explicit
            # strict tolerance. The 100 and 140 cases differ only in their budget.
            files = source_files('pd-neut-cwl_cosio-d20_2k')
            analysis = 'analysis/analysis.edi'
            budget = STAGE_CEILING if variant == 'stage-ceiling' else RAISED_BUDGET
            settings = (
                '_minimizer.descent ladder\n'
                '_minimizer.stop_rules shift_su\n'
                '_minimizer.chi_square_tolerance 1e-18\n'
                '_minimizer.shift_tolerance 1e-15\n'
                f'_minimizer.max_iterations {budget}\n'
            )
            files[analysis] = (
                re.sub(
                    rb'^_minimizer\.(?:descent|stop_rules?|chi_square_tolerance|shift_tolerance|max_iterations)\s+[^\n]*\n',
                    b'',
                    files[analysis],
                    flags=re.MULTILINE,
                )
                + ('\n' + settings).encode()
            )
        case 'singular-scales':
            files = dict(synthetic_files('release'))
            analysis = 'analysis/analysis.edi'
            files[analysis] = files[analysis].partition(b'\nloop_\n_alias.id')[0] + b'\n'
            twin = files['structures/lbco.edi'].replace(b'data_lbco\n', b'data_lbco_twin\n', 1)
            files['structures/lbco_twin.edi'] = twin
            experiment = 'experiments/hrpt.edi'
            # The two scales multiply identical intensities on every observation.
            files[experiment] = files[experiment].replace(b'lbco 8\n', b'lbco 8\nlbco_twin 1\n')
        case 'constant-in-noise':
            files = dict(synthetic_files('background-optimal'))
            experiment = 'experiments/bank.edi'
            tag = b'_data.intensity_meas_su\n'
            header = files[experiment].split(tag, 1)[0].replace(b'1 0 80\n', b'1 0 1.25\n')
            # The least-squares constant is 0.1. The scatter gives a reduced chi-square of 1 with
            # two degrees of freedom, so its uncertainty is 1 / sqrt(3).
            files[experiment] = header + tag + b'80 1.1 1\n80.4 -0.9 1\n80.8 0.1 1\n'
        case 'optional-start':
            files = {
                path: raw.replace(b'()', b'')
                for path, raw in source_files('pd-neut-cwl_lamn-3t2').items()
            }
            experiment = 'experiments/pattern.edi'
            files[experiment] = (
                files[experiment]
                .replace(
                    b'_instrument_profile.broad_lorentz_x 0\n',
                    b'_instrument_profile.broad_lorentz_x 0.03\n',
                )
                .replace(
                    b'_instrument_profile.broad_lorentz_y 0\n',
                    b'_instrument_profile.broad_lorentz_y 0.04\n',
                )
            )
        case 'optional-asymmetry':
            files = {
                path: raw.replace(b'()', b'')
                for path, raw in source_files('pd-neut-xray-cwl_pbso4-d1a-lab').items()
            }
            experiment = 'experiments/d1a.edi'
            files[experiment] = files[experiment].replace(
                b'_instrument_profile.asym_bb_a0 0\n', b'_instrument_profile.asym_bb_a0 0.02\n'
            )
        case 'stage-rwp':
            files = dict(synthetic_files('background-pair'))
        case _:
            return {}
    return files


def finish_rule_project(folder, variant):
    project = folder / variant
    write_files(project, project_files(variant))
    return project
