"""Make the rows of release-26.20.csv with the published 26.20 program.

    python release_table.py EXAMPLES OUTPUT NAME...

Run it with the wheel of the release installed. Auto fit of the release may end with values no
specimen has: a Lorentzian width, a displacement or a phase scale below zero, or a pseudo-Voigt
mixing outside 0 to 1 at an end of the pattern. Such a value is put to its limit and the rest is
fitted again by the same program, from its own end. That fit gives the physical columns; without
such a value they repeat the end of Auto fit.
"""

import csv
import shutil
import sys
import tempfile
from pathlib import Path

import edi

COLUMNS = [
    'example',
    'selection',
    'status',
    'weighted_sum_of_squares',
    'points',
    'free_terms',
    'note',
    'physical_sum_of_squares',
    'physical_fit_by',
    'physical_terms',
]
BY_THE_RELEASE = '26.20'
ROUNDING = 1e-6


def banks_of(project):
    """Return the datasets: a set measured together is one entry with several of them."""
    return [bank for item in project.experiments for bank in getattr(item, 'banks', (item,))]


def below_zero_never(project):
    """Return the values that no specimen has below zero, by the path a report gives them."""
    found = {}
    structures = list(project.structures)
    experiments = banks_of(project)
    for structure in structures:
        owner = 'structure' if len(structures) == 1 else f'structures[{structure.name}]'
        for atom in structure.atom_sites:
            found[f'{owner}.atom_sites[{atom.id}].adp_iso'] = atom.adp_iso
    for experiment in experiments:
        owner = 'experiment' if len(experiments) == 1 else f'experiments[{experiment.name}]'
        profile = getattr(experiment, 'instrument_profile', None)
        for name in dir(profile):
            if name.startswith('broad_lorentz_'):
                found[f'{owner}.instrument_profile.{name}'] = getattr(profile, name)
        for linked in getattr(experiment, 'linked_structures', ()):
            found[f'{owner}.linked_structures[{linked.structure_id}].scale'] = linked.scale
    # An atom may have a tensor alone, and a crystal's structure no scale.
    return {
        path: item
        for path, item in found.items()
        if item is not None and not item.user_constrained
    }


def own_values(project):
    """Return the values that follow no other one."""
    return [
        item
        for item in project.parameters
        if not (item.user_constrained or item.symmetry_constrained)
    ]


def widths_beside(path, values):
    """Return the paths of all Lorentzian widths of the bank that `path` is a width of."""
    bank, width, _ = path.partition('.broad_lorentz_')
    return {other for other in values if width and other.startswith(bank + width)}


def mixing_outside(project):
    """Return each bank's pseudo-Voigt mixing outside 0 to 1: the bank, its angles and limits."""
    found = []
    for bank in banks_of(project):
        profile = getattr(bank, 'peak_profile', None)
        if getattr(profile, 'mixing_eta_0', None) is None:
            continue
        constant, slope = profile.mixing_eta_0, profile.mixing_eta_1
        kept = [
            angle
            for angle, status in zip(bank.data.two_theta, bank.data.calc_status, strict=True)
            if status == 'incl'
        ]
        ends = []
        for angle in (min(kept), max(kept)):
            value = constant.value + slope.value * angle
            if not -ROUNDING <= value <= 1 + ROUNDING:
                ends.append((angle, float(value > 1)))
        if ends:
            found.append((bank, constant, slope, ends))
    return found


def mixing_at_its_limit(project, limited):
    """Hold each mixing outside 0 to 1 at its limit; return the paths of the held constants."""
    held = set()
    several = len(banks_of(project)) > 1
    for bank, constant, slope, ends in mixing_outside(project):
        number = len(limited) + len(held)
        owner = f'experiments[{bank.name}]' if several else 'experiment'
        path = f'{owner}.peak_profile.mixing_eta_'
        if len(ends) == 2 or path + '0' in limited:
            raise ValueError(f'{bank.name}: the mixing is outside at both ends')
        ((angle, limit),) = ends
        if slope.free:
            aliases = project.analysis.aliases
            aliases.create(id=f'constant_{number}', param=constant)
            aliases.create(id=f'slope_{number}', param=slope)
            project.analysis.constraints.create(
                id=f'mixing_{number}',
                expression=f'constant_{number} = {limit} - {angle!r} * slope_{number}',
            )
        else:
            constant.value, constant.free = limit - slope.value * angle, False
        held.add(path + '0')
    return held


def free_the_mixing(project):
    """Take back the relations that `mixing_at_its_limit` made."""
    analysis = project.analysis
    for relation in [one.id for one in analysis.constraints if one.id.startswith('mixing_')]:
        analysis.constraints.remove(relation)
        number = relation.removeprefix('mixing_')
        for name in ('constant', 'slope'):
            analysis.aliases.remove(f'{name}_{number}')


def physical_fit(project, points, terms, tried):
    """Fit the project with no value below zero; return the sum and the terms.

    Another Lorentzian width of the bank is fitted too if it is one of `tried`: the release may
    have held it where it fitted the one below zero.
    """
    values = below_zero_never(project)
    terms, limited, result = set(terms), set(), None
    while (
        below := {path for path, item in values.items() if item.value < 0} - limited
    ) or mixing_outside(project):
        limited |= below
        for path in below:
            values[path].value = 0
            values[path].free = False
        beside = {other for path in below for other in widths_beside(path, values)}
        for path in (beside & tried) - limited:
            values[path].free = True
            terms.add(path)
        limited |= mixing_at_its_limit(project, limited)
        result = project.analysis.fit(verbosity='off')
    if result is None:
        return None
    terms -= limited
    if len(terms) != len(project.free_parameters):
        raise ValueError(f'{len(terms)} names for {len(project.free_parameters)} fitted terms')
    return result.reduced_chi_square * (points - len(terms)), sorted(terms)


def row_of(example, selection, folder):
    """Return the row of the table for one Auto fit of the release."""
    row = {'example': example, 'selection': selection}
    try:
        project = edi.Project.load(str(folder))
    except (RuntimeError, ValueError) as error:
        # A file the release does not read yet.
        return row | {'status': 'no result', 'note': type(error).__name__}
    if selection == 'nothing selected':
        for parameter in project.free_parameters:
            parameter.free = False
    try:
        report = project.fit_sequence()
    except (RuntimeError, ValueError) as error:
        return row | {'status': 'refused', 'note': str(error)}
    terms = [term['path'] for term in report['parameters']]
    row |= {
        'status': report['status'],
        'weighted_sum_of_squares': report['weighted_sum_of_squares'],
        'points': report['n_points'],
        'free_terms': len(terms),
    }
    if report['status'] not in {'completed', 'handed_back'}:
        return row
    ends = [(report['weighted_sum_of_squares'], terms)]
    if mixing_outside(project) or any(
        item.value < 0 for item in below_zero_never(project).values()
    ):
        tried = {path for stage in report['stages'] for path in stage['tried']}
        for bank in banks_of(project):
            # A background that is estimated anew cannot be put back.
            if hasattr(bank, 'background_estimate'):
                bank.background_estimate.mode = 'manual'
        kept = [(item, item.value, item.free) for item in own_values(project)]
        fits = []
        for ask in (set(), tried):
            free_the_mixing(project)
            for item, value, free in kept:
                item.value, item.free = value, free
            fits.append(physical_fit(project, report['n_points'], terms, ask))
        ends = [fit for fit in fits if fit]
    total, names = min(ends)
    return row | {
        'physical_sum_of_squares': total,
        'physical_fit_by': BY_THE_RELEASE,
        'physical_terms': ' '.join(names),
    }


def main(examples, output, *names):
    with Path(output).open('w', encoding='utf-8', newline='') as file:
        table = csv.DictWriter(file, COLUMNS, restval='', lineterminator='\n')
        table.writeheader()
        for name in names:
            for selection in ('as shipped', 'nothing selected'):
                with tempfile.TemporaryDirectory() as scratch:
                    folder = Path(scratch) / 'project'
                    shutil.copytree(Path(examples) / name / 'project', folder)
                    table.writerow(row_of(name, selection, folder))
                file.flush()


if __name__ == '__main__':
    main(*sys.argv[1:])
