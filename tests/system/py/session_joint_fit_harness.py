"""The F-live producer's observed subprocess ( §P1.2b).

Runs the ONE live edi joint fit of the session — ``Project.load`` +
``fit_joint`` with a callback recording per-iteration history — inside the process the
native I/O observer was preloaded into, and emits the complete result as JSON on stdout:
the outcome fields, the full value/ESD/start maps, per-bank metrics, the callback history,
and the post-fit model parameter table (the write-back evidence). The session fixture parses
this transcript; no consumer re-runs the fit.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

import edi

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
from tests.fixtures.loop_parameter_ids.reference_paths import (
    TOF_INSTRUMENT_FIELDS,
    TOF_PHASE_FIELDS,
    reference_paths,
)


def _model_parameters(project: object, source: Path) -> dict[str, list[float | None]]:
    """The post-fit model parameter table, keyed by the outcome's own path grammar."""
    mapped: dict[str, list[float | None]] = {}
    reference = reference_paths(source)

    def record(path: str, parameter: object) -> None:
        # A value that was not fitted, such as a cell length held fixed, has no uncertainty.
        uncertainty = parameter.uncertainty
        mapped[path] = [
            float(parameter.value),
            None if uncertainty is None else float(uncertainty),
        ]

    for field in ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma'):
        record(f'structure.cell.{field}', getattr(project.structure.cell, field))
    for site in project.structure.atom_sites:
        for field in ('fract_x', 'fract_y', 'fract_z', 'occupancy', 'adp_iso'):
            record(f'structure.atom_sites[{site.id}].{field}', getattr(site, field))
    for experiment in project.experiments:
        prefix = f'experiments[{experiment.name}]'
        for field in TOF_INSTRUMENT_FIELDS:
            record(
                f'{prefix}.instrument_profile.{field}',
                getattr(experiment.instrument_profile, field),
            )
        for row in experiment.microstructure:
            assert row.structure_id == reference[experiment.name]['structure'], (
                'The WISH microstructure row belongs to the independently declared phase'
            )
            for field in TOF_PHASE_FIELDS.values():
                record(f'{prefix}.microstructure[{row.structure_id}].{field}', getattr(row, field))
        for field in (
            'calib_d_to_tof_offset',
            'calib_d_to_tof_linear',
            'calib_d_to_tof_quadratic',
        ):
            record(f'{prefix}.instrument.{field}', getattr(experiment.instrument, field))
        for link in experiment.linked_structures:
            record(f'{prefix}.linked_structures[{link.structure_id}].scale', link.scale)
        for index, point in enumerate(experiment.background):
            identity = reference[experiment.name]['background'][index]
            record(f'{prefix}.background[{identity}].intensity', point.intensity)
        assert not hasattr(experiment.absorption, 'abscor2'), (
            'ADR-0123 excludes the retired coefficient from the observed joint state'
        )
        for field in ('abscor1',):
            parameter = getattr(experiment.absorption, field, None)
            if parameter is not None:
                record(f'{prefix}.absorption.{field}', parameter)
    return mapped


def main() -> int:
    """Load the project, run the one observed fit, emit the JSON transcript."""
    project = edi.Project.load(sys.argv[1])
    history: list[dict[str, float]] = []

    def on_iteration(progress: object) -> None:
        history.append({
            'iteration': int(progress.iteration),
            'reduced_chi_square': float(progress.reduced_chi_square),
            'rwp': float(progress.rwp),
        })

    outcome = project.fit_joint(on_iteration=on_iteration)
    model_parameters = _model_parameters(project, Path(sys.argv[1]))
    assert outcome.values.keys() <= model_parameters.keys(), (
        'The post-fit model table must include every live joint result key'
    )
    assert all(model_parameters[path][1] is not None for path in outcome.values), (
        'Every fitted value of the model must have an uncertainty'
    )
    payload = {
        'status': str(outcome.status).rsplit('.', maxsplit=1)[-1].lower(),
        'converged': bool(outcome.converged),
        'iterations': int(outcome.iterations),
        'reduced_chi_square': float(outcome.reduced_chi_square),
        'rwp': float(outcome.rwp),
        'values': {path: float(value) for path, value in outcome.values.items()},
        'uncertainty': {path: float(value) for path, value in outcome.uncertainty.items()},
        'banks': [
            {
                'name': bank.name,
                'n_points': int(bank.n_points),
                'rwp': float(bank.rwp),
                'chi_square': float(bank.chi_square),
            }
            for bank in outcome.banks
        ],
        'callback_history': history,
        'model_parameters': model_parameters,
    }
    json.dump(payload, sys.stdout)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
