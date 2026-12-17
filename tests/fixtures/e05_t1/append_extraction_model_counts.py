"""Project independent model selections onto the saved extraction inputs."""

import argparse
import hashlib
import json
from pathlib import Path

import gemmi

from tests.fixtures.e04_t1.generate import ROOT, scalars, tables
from tests.fixtures.e05_t1.append_ceria_model_counts import (
    CELL_FIELDS,
    INSTRUMENT_FIELDS,
    TCH_FIELDS,
    read_block,
)
from tests.fixtures.example_catalogue.current_selection import SUCROSE_PAWLEY

HERE = Path(__file__).resolve().parent
EXAMPLES = (
    (
        'pd-neut-cwl_lbco-hrpt_start-2',
        'pd-neut-cwl_lbco-hrpt_le-bail',
        'lbco',
        'hrpt',
        'le_bail',
        ('hrpt.preferred_orientation.', 'hrpt.absorption.'),
    ),
    (
        'pd-xray-cwl_pbso4-lab',
        'pd-xray-cwl_pbso4-lab_pawley',
        'pbso4',
        'lab',
        'pawley',
        ('pbso4.atom_site.',),
    ),
)


def declarations(project, phase, detector):
    structure = project / 'structures' / f'{phase}.edi'
    experiment = project / 'experiments' / f'{detector}.edi'
    model = scalars(structure)
    settings = scalars(experiment)
    loops = tables(experiment)
    common = {
        'cell_fields': sorted(key for key in model if key.startswith('_cell.')),
        'space_group': model['_space_group.name_h_m'],
        'peak': settings['_peak.type'],
        'peak_and_instrument_fields': sorted(
            key for key in settings if key.startswith(('_peak.', '_instrument.'))
        ),
        'beam': settings['_experiment_type.beam_mode'],
        'probe': settings['_experiment_type.radiation_probe'],
        'background_type': settings['_background.type'],
        'background_fields': [(row.get('id'), sorted(row)) for row in loops['background']],
        'linked_phases': [row['structure_id'] for row in loops['linked_structure']],
    }
    sites = [(row['id'], row['adp_type']) for row in tables(structure).get('atom_site', [])]
    return common, model.get('_structure.calc_method', 'rietveld'), sites, settings, loops


def projected_row(source, case, phase, detector, method, omissions):
    previous = ROOT / 'docs/user/cli' / source['id'] / 'project'
    current = ROOT / case['path']
    old, _, old_sites, old_settings, old_loops = declarations(previous, phase, detector)
    new, declared, new_sites, new_settings, new_loops = declarations(current, phase, detector)
    if old != new or declared != method:
        raise ValueError('Extraction count projection requires the same declared cell and profile')
    if method == 'le_bail':
        if (
            new_sites != old_sites
            or 'preferred_orientation' not in old_loops
            or 'preferred_orientation' in new_loops
            or '_absorption.type' not in old_settings
            or '_absorption.type' in new_settings
        ):
            raise ValueError('Le Bail projection drops the removed orientation and absorption')
    elif not old_sites or new_sites or new_loops['linked_structure'][0]['scale']['free']:
        raise ValueError('Pawley projection requires the atomless input with a fixed scale')

    for relative, digest in case['inputs_sha256'].items():
        if hashlib.sha256((current / relative).read_bytes()).hexdigest() != digest:
            raise ValueError(f'Extraction count input changed: {relative}')

    names = [name for name in source['parameter_names'] if not name.startswith(omissions)]
    return {
        'id': case['id'],
        'n_parameters': len(names),
        'parameter_names': names,
        'experiments': [detector],
        'reference_projection': {
            'source_case': source['id'],
            'removed_prefixes': list(omissions),
            'rule': 'Keep existing cell, linked scale and active experiment slots. Count saved '
            'sites regardless of free flags and exclude intensities generated during a fit.',
        },
    }


def sucrose_row(case):
    project = ROOT / case['path']
    for relative, digest in case['inputs_sha256'].items():
        if hashlib.sha256((project / relative).read_bytes()).hexdigest() != digest:
            raise ValueError(f'Sucrose count and CLI inputs differ: {relative}')
    structure = read_block(project / 'structures/sucrose.edi')
    experiment = read_block(project / 'experiments/bm11.edi')
    widths = (*TCH_FIELDS, 'asym_fcj_sl', 'asym_fcj_dl')
    backgrounds = list(experiment.find_values('_background.id'))
    phases = list(experiment.find_values('_linked_structure.structure_id'))
    experiment_types = {
        '_experiment_type.radiation_probe': 'xray',
        '_experiment_type.beam_mode': 'constant wavelength',
        '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
        '_background.type': 'line-segment',
        '_absorption.type': 'none',
    }
    if any(
        gemmi.cif.as_string(experiment.find_value(tag)) != expected
        for tag, expected in experiment_types.items()
    ):
        raise ValueError('The sucrose count requires its declared CW X-ray profile and background')
    if (
        structure.find_value('_structure.calc_method') != 'pawley'
        or structure.find_values('_atom_site.id')
        or not all(structure.find_value('_cell.' + field) for field in CELL_FIELDS)
        or phases != [structure.name]
    ):
        raise ValueError('The sucrose count requires its declared atomless structure and scale')
    if (
        not all(experiment.find_value('_instrument_profile.' + field) for field in widths)
        or not backgrounds
        or len(backgrounds) != len(set(backgrounds))
    ):
        raise ValueError('The sucrose count requires each saved width and unique background row')
    names = [
        *(f'{structure.name}.cell.{field}' for field in CELL_FIELDS),
        *(f'{experiment.name}.instrument.{field}' for field in INSTRUMENT_FIELDS),
        *(f'{experiment.name}.instrument_profile.{field}' for field in widths),
        *(f'{experiment.name}.background.{row}.intensity' for row in backgrounds),
        f'{experiment.name}.linked_structure.{structure.name}.scale',
    ]
    return {
        'id': case['id'],
        'n_parameters': len(names),
        'parameter_names': names,
        'experiments': [experiment.name],
        'reference_projection': {
            'source_case': case['id'],
            'rule': 'Gemmi reads the saved cell, TCH/FCJ profile, background and scale link. '
            'Use the independent eight X-ray CW instrument slots, including fixed fields. '
            'Count line-segment intensities and exclude generated Pawley reflection intensities.',
            'input_sha256': case['inputs_sha256'],
        },
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sucrose', action='store_true', help='append the 11-BM Pawley count')
    args = parser.parse_args()
    path = HERE / 'model_counts.json'
    document = json.loads(path.read_text())
    selected = {row['id']: row for row in document['cases']}
    cli = {row['id']: row for row in json.loads((HERE / 'cli.json').read_text())['cases']}
    if args.sucrose:
        if SUCROSE_PAWLEY in selected:
            raise ValueError('The independent count append cannot replace a row')
        document['cases'].append(sucrose_row(cli[SUCROSE_PAWLEY]))
    else:
        for previous, added, phase, detector, method, omissions in EXAMPLES:
            if added in selected:
                raise ValueError('The independent count append cannot replace a row')
            document['cases'].append(
                projected_row(selected[previous], cli[added], phase, detector, method, omissions)
            )
    path.write_text(json.dumps(document, indent=2) + '\n')


if __name__ == '__main__':
    main()
