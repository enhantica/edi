#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Generate/check the Examples presentation index from committed project records.

The project record gives the title and description; the experiment axes, the description
(dimensionality, polarisation, instrument and facility, ADR-0054), the fit method and the
fitting mode come from their ordinary native categories, and the purpose from whether any
experiment has measured data.
"""

import argparse
import json
import re
import shlex
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
CATALOG = ROOT / 'app/examples/metadata.json'
TAGS = ROOT / 'app/examples/tags.json'


def experiment_blocks(path: Path) -> list[tuple[str, str]]:
    """Return each bank's ID and text, keeping the file stem for a single block."""
    contents = path.read_text(encoding='utf-8')
    starts = []
    offset = 0
    in_text = False
    for line in contents.splitlines(keepends=True):
        if line.startswith(';'):
            in_text = not in_text
        elif not in_text and line.startswith('data_'):
            starts.append((line.split()[0][5:], offset))
        offset += len(line)
    if len(starts) < 2:
        return [(path.stem, contents)]
    ends = [offset for _, offset in starts[1:]] + [len(contents)]
    return [(name, contents[start:end]) for (name, start), end in zip(starts, ends, strict=True)]


def scalars(path: Path, contents: str | None = None) -> dict[str, str]:
    result: dict[str, str] = {}
    if contents is None:
        contents = path.read_text(encoding='utf-8')
    for line in contents.splitlines():
        if line.startswith('_'):
            tokens = shlex.split(line, comments=True)
            if len(tokens) == 2:
                if tokens[0] in result:
                    raise ValueError(f'{path}: duplicate scalar {tokens[0]}')
                result[tokens[0]] = '' if tokens[1] in {'?', '.'} else tokens[1]
    return result


def structure_values(structures: list[Path]) -> list[str]:
    """Every example has a crystal structure; one with moments is magnetic too."""
    magnetic = any(
        re.search(r'^_atom_site_moment\.', p.read_text(encoding='utf-8'), re.MULTILINE)
        for p in structures
    )
    return ['crystal', 'magnetic'] if magnetic else ['crystal']


def fit_methods(structures: list[Path]) -> list[str]:
    """How the project's structures get their intensities, as the tag registry names and orders it.

    A structure file without the setting is a Rietveld one, the default.
    """
    methods = set()
    for path in structures:
        found = re.search(
            r'^_structure\.calc_method +(\S+)', path.read_text('utf-8'), re.MULTILINE
        )
        methods.add(found[1].replace('_', ' ') if found else 'rietveld')
    order = list(json.loads(TAGS.read_text(encoding='utf-8'))['tags']['calculation'])
    return sorted(methods, key=order.index)


def example_ids() -> list[str]:
    """The catalogue cases and the declared app-only examples (ADR-0048), in registry order."""
    registry = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text(encoding='utf-8'))
    return [
        row['id'] for row in registry['projects'] if row.get('user-facing') or row.get('app-only')
    ]


def describe(example_id: str) -> dict[str, object]:
    """The presentation entry of one catalogue case, from its committed project records."""
    project = ROOT / 'docs/user/cli' / example_id / 'project'
    record = project / 'project.edi'
    analysis = project / 'analysis/analysis.edi'
    metadata = scalars(record)
    sample, origin = metadata['_metadata.title'].rsplit(' · ', 1)
    experiments = sorted((project / 'experiments').glob('*.edi'))
    axes = {
        'sampleForm': 'sample_form',
        'beamMode': 'beam_mode',
        'probe': 'radiation_probe',
        'scatteringType': 'scattering_type',
    }
    described = [
        scalars(path, text) for path in experiments for _, text in experiment_blocks(path)
    ]
    values = {
        key: sorted({block['_experiment_type.' + field] for block in described})
        for key, field in axes.items()
    }
    # Measured data held in the file, or linked to a file, a collection entry or a web
    # address (ADR-0130).
    measured = any(
        re.search(
            r'^_(data|refln)\.|^_data_source\.(path|collection_id|url) ',
            p.read_text(encoding='utf-8'),
            re.MULTILINE,
        )
        for p in experiments
    )
    values.update(
        purpose=['refinement' if measured else 'simulation'],
        fittingMode=[scalars(analysis)['_fitting_mode.type']],
        facilities=sorted({item.get('_instrument.facility', '') for item in described}),
        instruments=sorted({item.get('_instrument.name', '') for item in described}),
        dimensionality=sorted({
            item.get('_experiment_type.dimensionality') or '1d' for item in described
        }),
    )
    values['polarisation'] = sorted({
        (item.get('_experiment_type.polarisation') or 'unpolarised')
        if item.get('_experiment_type.radiation_probe', 'neutron') == 'neutron'
        else '__not_applicable__'
        for item in described
    })
    structures = sorted((project / 'structures').glob('*.edi'))
    values['structure'] = structure_values(structures)
    values['calculation'] = fit_methods(structures)
    sources = [record, analysis, *experiments, *structures]
    return {
        'samples': sample.split(' / '),
        'origin': origin,
        'detail': metadata['_metadata.description'],
        'values': values,
        'searchAliases': [
            example_id,
            metadata['_metadata.title'],
            metadata['_metadata.description'],
        ],
        'sources': [p.relative_to(ROOT).as_posix() for p in sources],
    }


def generate() -> dict[str, object]:
    return {
        'schema': 1,
        'examples': {example_id: describe(example_id) for example_id in example_ids()},
    }


# The longest description that stays on one line of the Examples list.
DETAIL_LIMIT = 72

# Simulations precede fits (ADR-0080). Powder fits precede single crystal; scans
# follow other powder fits. Single-crystal cases retain their declared registry order.
TECHNIQUES = ('neut-cwl', 'neut-tof', 'xray-cwl', 'neut-xray-cwl')


def order_key(example_id: str, values: dict[str, list[str]]) -> tuple[int, int, int, int]:
    technique = example_id.split('_', 1)[0].split('-', 1)[1]
    if technique not in TECHNIQUES:
        raise ValueError(f'{example_id}: technique {technique!r} has no place in TECHNIQUES')
    return (
        values['purpose'] != ['simulation'],
        values['sampleForm'] != ['powder'],
        values['fittingMode'] == ['sequential'],
        TECHNIQUES.index(technique) if values['sampleForm'] == ['powder'] else 0,
    )


def order_problems(examples: dict[str, dict[str, object]]) -> list[str]:
    """The examples listed out of the declared order, each against the one before it."""
    problems = []
    previous = None
    for example_id, entry in examples.items():
        key = order_key(example_id, entry['values'])
        if previous is not None and key < previous[1]:
            problems.append(f'{example_id} is listed after {previous[0]}')
        previous = (example_id, key)
    return problems


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    generated = generate()
    problems = order_problems(generated['examples'])
    # A description shows on one line of the Examples list at the default sidebar width.
    long = [
        f'{example_id}: {len(entry["detail"])} characters'
        for example_id, entry in generated['examples'].items()
        if len(entry['detail']) > DETAIL_LIMIT
    ]
    if long:
        parser.exit(
            1,
            f'Example descriptions over {DETAIL_LIMIT} characters wrap in the Examples list; '
            'shorten their _metadata.description:\n  ' + '\n  '.join(long) + '\n',
        )
    if problems:
        parser.exit(
            1,
            'Examples out of order; move their rows in docs/user/cli/projects.yml:\n  '
            + '\n  '.join(problems)
            + '\n',
        )
    if args.check:
        committed = json.loads(CATALOG.read_text(encoding='utf-8'))
        if committed != generated or list(committed['examples']) != list(generated['examples']):
            parser.exit(
                1,
                'Example metadata differs from its source project records; '
                'run tools/dev/example_metadata.py\n',
            )
        print('Example metadata matches all bundled source project records')
    else:
        CATALOG.write_text(
            json.dumps(generated, ensure_ascii=False, indent=2) + '\n', encoding='utf-8'
        )


if __name__ == '__main__':
    main()
