#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Build or check a data collection: plain files and one index.json (edi ADR-0068).

    python tools/data/build_collection.py populate OUTPUT   # the examples and tutorial files
    python tools/data/build_collection.py index OUTPUT      # (re)write OUTPUT/index.json
    python tools/data/build_collection.py check OUTPUT      # index, files and schema agree

A collection (ADR-0068) is `structures/`, `experiments/`, `data/` and `projects/` beside
`index.json`. Each
file may have a sidecar `<file>.meta.json` holding what the file does not say about itself (a
name, a description, the facility); `populate` writes those from the examples' metadata, and
`index` folds them into the entries with the file's sha256 and size. The schema is
`edi-data-index/1`: entries with an id, a kind (structure, experiment, data or project), name,
description, formula (Hill notation, as the file states it or counted from its atom sites),
elements (the symbols present, Hill order), space_group, cell, radiation, technique, instrument,
facility, source and files, each file with path, format, sha256 and bytes. A case's project entry
also carries its case record as `case` (edi ADR-0080), which readers that do not know it ignore.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import re
import shutil
import sys
import zipfile
from pathlib import Path

import gemmi

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/dev'))
from example_metadata import describe, experiment_blocks  # noqa: E402

EXAMPLES = ROOT / 'docs/user/cli'
METADATA = ROOT / 'app/examples/metadata.json'
TUTORIAL_FILES = ROOT / 'app/tutorials/files'
TUTORIALS = ROOT / 'docs/user/tutorials'
COLLECTION_STRUCTURES = ROOT / 'data/collection/structures'
try:
    import edi  # the core reader, for `check`; `populate` and `index` need no build
except ImportError:  # pragma: no cover - the environment decides
    edi = None

SAME_PLACE = 0.005  # in fractions of the cell: a file's rounded 0.3333 is a third
SCHEMA = 'edi-data-index/1'
KINDS = ('structure', 'experiment', 'data', 'project')
FOLDERS = {
    'structure': 'structures',
    'experiment': 'experiments',
    'data': 'data',
    'project': 'projects',
}
FORMATS = {
    '.cif': 'cif',
    '.edi': 'edi',
    '.xye': 'xye',
    '.xy': 'xy',
    '.dat': 'dat',
    '.txt': 'txt',
    '.csv': 'csv',
    '.int': 'int',
    '.hkl': 'hkl',
    '.nxs': 'nxs',
    '.nx5': 'nx5',
    '.h5': 'h5',
    '.hdf5': 'hdf5',
    '.irf': 'irf',
    '.zip': 'zip',
}
GROUP_NAMES = (
    '_space_group.name_h_m',
    '_space_group.name_H-M_alt',
    '_space_group_name_H-M_alt',
    '_symmetry_space_group_name_H-M',
)
ELEMENT = re.compile(r'^[A-Z][a-z]?')


def sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open('rb') as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b''):
            digest.update(chunk)
    return digest.hexdigest()


def cif_value(text: str, tag: str) -> str:
    match = re.search(r'^' + re.escape(tag) + r'[ \t]+(.+?)[ \t]*$', text, re.MULTILINE)
    if not match:
        return ''
    value = match.group(1).strip()
    if len(value) >= 2 and value[0] == value[-1] and value[0] in '\'"':
        value = value[1:-1]
    return value


def number(text: str) -> float | None:
    try:
        return float(re.sub(r'\(.*\)$', '', text))
    except ValueError:
        return None


def hill(symbols: list[str]) -> str:
    unique = sorted(set(symbols))
    if 'C' in unique:
        unique = (
            ['C'] + (['H'] if 'H' in unique else []) + [s for s in unique if s not in {'C', 'H'}]
        )
    return ' '.join(unique)


def hill_formula(formula: str) -> str:
    """A stated formula with its elements in Hill order, each with its count as written.

    One that is not element and count parted by spaces stays as it is: the core orders it.
    """
    parts = re.findall(r'(?<!\S)([A-Z][a-z]?)([0-9.]*)(?!\S)', formula)
    counts = dict(parts)
    if not parts or len(counts) != len(formula.split()):
        return formula
    return ' '.join(symbol + counts[symbol] for symbol in hill(list(counts)).split())


def site_multiplicity(text: str, fields: dict) -> int:
    """How many atoms a site puts in the cell: as its row says, else by the space group's symmetry.

    0 when neither tells it, as in a magnetic group that the rows give no multiplicity for.
    """
    for tag in ('multiplicity', 'site_symmetry_multiplicity', 'symmetry_multiplicity'):
        if (stated := fields.get(tag, '')).isdigit():
            return int(stated)
    name = next((v for v in (cif_value(text, tag) for tag in GROUP_NAMES) if v), '')
    code = cif_value(text, '_space_group.coord_system_code')
    group = gemmi.find_spacegroup_by_name(
        f'{name}:{code}'.upper() if code in {'1', '2', 'h', 'r'} else name
    )
    group = group or gemmi.find_spacegroup_by_name(name)
    place = [number(fields.get(f'fract_{axis}', '')) for axis in 'xyz']
    if group is None or None in place:
        return 0
    orbit = []
    for operation in group.operations():
        image = operation.apply_to_xyz(place)
        if not any(
            all(
                abs((a - b + 0.5) % 1 - 0.5) < SAME_PLACE
                for a, b in zip(image, other, strict=True)
            )
            for other in orbit
        ):
            orbit.append(image)
    return len(orbit)


def counted_formula(sites: list[tuple[str, int, float]]) -> str:
    """The formula of sites given as element, multiplicity and occupancy, like `Ba0.5 Co La0.5 O3`.

    The counts are per formula unit: the atoms in the cell over the multiplicities' common factor,
    and over that of the counts when these are whole.
    """
    unit = math.gcd(*(multiplicity for _, multiplicity, _ in sites))
    counts = dict.fromkeys((symbol for symbol, _, _ in sites), 0.0)
    for symbol, multiplicity, occupancy in sites:
        counts[symbol] += multiplicity * occupancy / unit
    if all(abs(count - round(count)) < 1e-6 and count > 0.5 for count in counts.values()):
        common = math.gcd(*(round(count) for count in counts.values()))
        counts = {symbol: count / common for symbol, count in counts.items()}
    texts = {symbol: f'{round(count, 3):g}' for symbol, count in counts.items()}
    return ' '.join(
        symbol + (texts[symbol] if texts[symbol] != '1' else '')
        for symbol in hill([symbol for symbol in counts if texts[symbol] != '0']).split()
    )


def atom_sites(text: str) -> list[tuple[str, int, float]]:
    """The element, multiplicity (0 when not known) and occupancy of each atom site of a file."""
    loop = re.search(r'loop_\s*((?:_atom_site[._][A-Za-z_]+\s*)+)((?:.+\n)+?)(?:\n|loop_|$)', text)
    if not loop:
        return []
    names = [re.sub(r'^_atom_site[._]', '', tag) for tag in loop.group(1).split()]
    sites = []
    for row in loop.group(2).splitlines():
        site = dict(zip(names, row.split(), strict=False))
        kind = site.get('type_symbol', '')
        if match := ELEMENT.match('D' if kind == '2H' else kind):
            occupancy = number(site.get('occupancy', ''))
            sites.append((
                match.group(0),
                site_multiplicity(text, site),
                1.0 if occupancy is None else occupancy,
            ))
    return sites


def structure_facts(text: str) -> dict:
    """What a structure file says about itself: space group, cell and the elements present."""
    facts = {}
    group = ''
    for tag in GROUP_NAMES:
        group = group or cif_value(text, tag)
    formula = cif_value(text, '_chemical_formula_sum') or cif_value(text, '_chemical_formula.sum')
    if formula:
        facts['formula'] = hill_formula(formula)
    if group:
        facts['space_group'] = group
    # The project's dotted tags (`_cell.length_a`) or a plain CIF's (`_cell_length_a`, as COD
    # writes them).
    cell = [
        number(cif_value(text, f'_cell.{name}') or cif_value(text, f'_cell_{name}'))
        for name in (
            'length_a',
            'length_b',
            'length_c',
            'angle_alpha',
            'angle_beta',
            'angle_gamma',
        )
    ]
    if all(v is not None for v in cell):
        facts['cell'] = cell
    if sites := atom_sites(text):
        facts['elements'] = hill([symbol for symbol, _, _ in sites]).split()
        # A file that states no formula gives the one its sites have, or its elements without
        # counts when the multiplicity of a site is not known.
        if 'formula' not in facts:
            known = all(multiplicity for _, multiplicity, _ in sites)
            facts['formula'] = (known and counted_formula(sites)) or ' '.join(facts['elements'])
    return facts


# The facts an experiment file states about itself.
FILE_FACTS = {'radiation', 'technique', 'instrument', 'facility'}


def experiment_facts(text: str) -> dict:
    facts = {}
    probe = cif_value(text, '_experiment_type.radiation_probe')
    if probe:
        facts['radiation'] = probe
    form = cif_value(text, '_experiment_type.sample_form')
    mode = cif_value(text, '_experiment_type.beam_mode')
    if form or mode:
        facts['technique'] = ' '.join(part for part in (form, mode) if part)
    for tag, key in (('_instrument.name', 'instrument'), ('_instrument.facility', 'facility')):
        value = cif_value(text, tag)
        # '?' (unknown) and '.' (not applicable) are no name.
        if value and value not in {'?', '.'}:
            facts[key] = value
    return facts


def linked_structures(text: str) -> list[str]:
    """The structure ids an experiment links: its `_linked_structure` loop or single tag."""
    single = cif_value(text, '_linked_structure.structure_id')
    if single:
        return [single]
    match = re.search(
        r'^loop_\s*\n((?:_linked_structure\.\S+[ \t]*\n)+)((?:[^_\n][^\n]*\n?)*)',
        text,
        re.MULTILINE,
    )
    if not match:
        return []
    tags = match.group(1).split()
    if '_linked_structure.structure_id' not in tags:
        return []
    column = tags.index('_linked_structure.structure_id')
    ids = []
    for row in match.group(2).splitlines():
        parts = row.split()
        if len(parts) > column and parts[0] != 'loop_':
            ids.append(parts[column].strip('\'"'))
    return ids


# A powder pattern's columns in a `_data` loop: the axis, the counts and their su.
DATA_COLUMNS = (
    ('_data.two_theta', '_data.time_of_flight'),
    ('_data.intensity_meas',),
    ('_data.intensity_meas_su',),
)


def measured_pattern(text: str) -> list[tuple[str, str, str]]:
    """The measured points of an experiment's `_data` loop, as text; empty without one.

    Values keep the file's spelling, so the exported pattern holds exactly the project's points.
    """
    match = re.search(
        r'^loop_\s*\n((?:_data\.\S+[ \t]*\n)+)((?:[^_\n#][^\n]*\n?)*)', text, re.MULTILINE
    )
    if not match:
        return []
    tags = match.group(1).split()
    try:
        columns = [next(tags.index(tag) for tag in names if tag in tags) for names in DATA_COLUMNS]
    except StopIteration:
        return []
    rows = []
    for line in match.group(2).splitlines():
        cells = line.split()
        if len(cells) == len(tags):
            rows.append(tuple(cells[column] for column in columns))
    return rows


REFLECTION_COLUMNS = (
    '_refln.index_h',
    '_refln.index_k',
    '_refln.index_l',
    '_refln.intensity_meas',
    '_refln.intensity_meas_su',
)


def measured_reflections(text: str) -> str:
    """Export the existing measured reflection tokens, without calculated columns."""
    block = gemmi.cif.read_string(text).sole_block()
    # Time-of-flight reflections each have their own wavelength, which the data load needs.
    columns = list(REFLECTION_COLUMNS)
    if block.find_values('_refln.wavelength'):
        columns.append('_refln.wavelength')
    table = block.find(columns)
    if not table:
        return ''
    return (
        'data_reflections\n\nloop_\n'
        + '\n'.join(columns)
        + '\n'
        + ''.join(' '.join(row) + '\n' for row in table)
    )


def export_measured_data(experiment: Path, output: Path, case: str, common: dict) -> int:
    """Publish one measured-data entry for each bank in the experiment."""
    data = experiment.parent.parent.parent / 'data'
    return sum(
        _export_measured_bank(data, name, text, output, case, common)
        for name, text in experiment_blocks(experiment)
    )


def _export_measured_bank(
    data: Path, name: str, text: str, output: Path, case: str, common: dict
) -> int:
    # A case keeps its own copy of what its experiment does not hold: reflections as measured, or
    # the template's pattern of a linked scan.
    supplied = next((f for f in (data / f'{name}.hkl', data / f'{name}.xye') if f.is_file()), None)
    if supplied:
        target = output / 'data' / f'{case}-{supplied.name}'
        shutil.copyfile(supplied, target)
    elif reflections := measured_reflections(text):
        target = output / 'data' / f'{case}-{name}.hkl'
        target.write_text(reflections, encoding='utf-8')
    elif pattern := measured_pattern(text):
        target = output / 'data' / f'{case}-{name}.xye'
        target.write_text(''.join(' '.join(row) + '\n' for row in pattern), encoding='utf-8')
    else:
        return 0
    write_sidecar(target, {'id': f'{case}-{name}-data', **common})
    return 1


def export_scan(project: Path, output: Path, case: str, common: dict) -> int:
    """Publish a scan's data files twice, zipped and as one entry of plain files.

    The zip lets a tutorial declare its own scan folder; the entry, in bytewise name order, is what
    a project links (edi ADR-0130). The files are in the project's scan folder, or in the case's
    `scan` when the project links them.
    """
    analysis = '\n'.join(
        path.read_text(encoding='utf-8') for path in sorted((project / 'analysis').glob('*.edi'))
    )
    declared = re.search(r'^_sequential_fit\.data_dir\s+(\S+)', analysis, flags=re.MULTILINE)
    if not declared:
        return 0
    folders = (project / declared.group(1), project.parent / 'scan')
    source = next((folder for folder in folders if folder.is_dir()), None)
    if source is None:
        return 0
    scan_files = sorted(
        (file for file in source.iterdir() if file.is_file()),
        key=lambda file: file.name.encode(),
    )
    target = output / 'data' / f'{case}-scan.zip'
    with zipfile.ZipFile(target, 'w', zipfile.ZIP_DEFLATED) as zipped:
        for file in scan_files:
            zipped.write(file, file.name)
    write_sidecar(target, {'id': f'{case}-scan', **common})
    folder = output / 'data' / f'{case}-scan-files'
    if folder.is_dir():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    for file in scan_files:
        shutil.copyfile(file, folder / file.name)
    write_sidecar(folder, {'id': f'{case}-scan-files', **common})
    return 2


def publish_file(file: Path, folder: Path, prefix: str, facts: dict, meta: dict) -> None:
    """Copy a file into a collection folder as ``<prefix>-<name>``, its entry id the same stem."""
    target = folder / f'{prefix}-{file.name}'
    shutil.copyfile(file, target)
    write_sidecar(target, {**facts, 'id': f'{prefix}-{file.stem}', **meta})


def export_instruments(folder: Path, output: Path, case: str, common: dict) -> int:
    """Publish the instrument files a case's tutorial loads, each under the case's own id."""
    files = sorted((folder / 'data').glob('*.irf'))
    for file in files:
        publish_file(file, output / 'data', case, common, {'name': file.name})
    return len(files)


def write_sidecar(path: Path, meta: dict) -> None:
    meta = {k: v for k, v in meta.items() if v not in ('', None, [])}
    path.with_name(path.name + '.meta.json').write_text(
        json.dumps(meta, ensure_ascii=False, indent=1) + '\n', encoding='utf-8'
    )


def sample_facts(structure_texts: list[str]) -> dict:
    """The sample's formula and elements from a project's structure files.

    One structure, or several with the same formula, give that formula; other phases give the
    union of their elements as one formula without counts, which is what the amount-free search
    needs. Empty when no file names an element.
    """
    formulas = []
    symbols: set[str] = set()
    for text in structure_texts:
        facts = structure_facts(text)
        if facts.get('formula'):
            formulas.append(facts['formula'])
        symbols.update(facts.get('elements', []))
    out: dict = {}
    if symbols:
        out['elements'] = hill(sorted(symbols)).split()
    if len(set(formulas)) == 1:
        out['formula'] = formulas[0]
    elif symbols:
        out['formula'] = ' '.join(out['elements'])
    return out


def tutorial_cases(metadata: dict) -> dict:
    """Cases with a published notebook but no app example, described from their project records.

    A notebook downloads its project from the collection by the case id (edi ADR-0075), so every
    tutorial's case is in the collection even when the app's Examples list does not show it.
    """
    return {
        source.stem: describe(source.stem)
        for source in sorted(TUTORIALS.glob('*.py'))
        if source.stem not in metadata
        and (EXAMPLES / source.stem / 'project/project.edi').is_file()
    }


# A value's free mark: `()`, or the s.u. in brackets that marks it free with its uncertainty.
FREE_MARK = re.compile(r'(?<=[0-9.])\(\d*\)')


def starting_model(source: Path, target: Path) -> None:
    """A structure or experiment as a starting model: its values with nothing marked free.

    Loading one from the collection adds a starting point to a project; which parameters to fit
    is the user's choice (the owner, 2026-11-11). The project archives keep their marks.
    """
    target.write_text(FREE_MARK.sub('', source.read_text(encoding='utf-8')), encoding='utf-8')


def populate(output: Path) -> int:
    metadata = json.loads(METADATA.read_text())['examples']
    metadata = {**metadata, **tutorial_cases(metadata)}
    for folder in FOLDERS.values():
        (output / folder).mkdir(parents=True, exist_ok=True)
    count = 0
    for example, meta in sorted(metadata.items()):
        project = EXAMPLES / example / 'project'
        if not (project / 'project.edi').is_file():
            continue
        values = meta.get('values', {})

        def first(key: str, values: dict = values) -> str:
            return (values.get(key) or [''])[0]

        structure_texts = [
            f.read_text(errors='replace') for f in sorted((project / 'structures').glob('*.edi'))
        ]
        common = {
            **sample_facts(structure_texts),
            'name': ' / '.join(meta.get('samples', [])),
            'description': meta.get('detail', ''),
            'radiation': first('probe'),
            'technique': ' '.join(
                part for part in (first('sampleForm'), first('beamMode')) if part
            ),
            'instrument': first('instruments'),
            'facility': first('facilities'),
            'source': 'EasyDiffraction',
        }
        # The whole project, zipped with its folder name inside, as the Project page opens it.
        archive = output / 'projects' / f'{example}.zip'
        with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as zipped:
            for file in sorted(project.rglob('*')):
                if file.is_file():
                    zipped.write(file, Path(example) / file.relative_to(project))
        write_sidecar(archive, {'id': example, **common})
        count += 1
        for structure in sorted((project / 'structures').glob('*.edi')):
            target = output / 'structures' / f'{example}-{structure.stem}.edi'
            starting_model(structure, target)
            write_sidecar(
                target,
                {
                    'id': f'{example}-{structure.stem}',
                    'name': ' / '.join(meta.get('samples', [])),
                    'description': common['description'],
                    'source': 'EasyDiffraction',
                },
            )
            count += 1
        for experiment in sorted((project / 'experiments').glob('*.edi')):
            target = output / 'experiments' / f'{example}-{experiment.stem}.edi'
            starting_model(experiment, target)
            # The structures it links, by their entry ids: Load from the web brings them with it.
            linked = list(
                dict.fromkeys(
                    f'{example}-{name}'
                    for _, text in experiment_blocks(experiment)
                    for name in linked_structures(text)
                    if (project / 'structures' / f'{name}.edi').is_file()
                )
            )
            write_sidecar(
                target, {'id': f'{example}-{experiment.stem}', 'structures': linked, **common}
            )
            count += 1
            count += export_measured_data(experiment, output, example, common)
        count += export_scan(project, output, example, common)
        count += export_instruments(project.parent, output, example, common)
    # The tutorials' inputs: a structure CIF and a measured pattern, both of the CIF's sample.
    tutorial_sample = sample_facts([
        f.read_text(errors='replace') for f in sorted(TUTORIAL_FILES.glob('*.cif'))
    ])
    for file in sorted(TUTORIAL_FILES.iterdir()):
        kind = 'structure' if file.suffix == '.cif' else 'data'
        meta = {
            'name': 'La0.5Ba0.5CoO3' + ('' if kind == 'structure' else ' pattern from HRPT'),
            'description': "The onboarding tutorials' input",
            'source': 'EasyDiffraction',
        }
        if kind == 'data':
            meta.update({
                'radiation': 'neutron',
                'technique': 'powder constant wavelength',
                'instrument': 'HRPT',
                'facility': 'PSI',
            })
        publish_file(file, output / FOLDERS[kind], 'tutorial', tutorial_sample, meta)
        count += 1
    # Structures published on their own, each with its sidecar (a citation where it has one):
    # a magnetic CIF the Examples do not hold, offered under Load structure > From web.
    for file in sorted(COLLECTION_STRUCTURES.glob('*')):
        if file.name.endswith('.meta.json') or not file.is_file():
            continue
        target = output / FOLDERS['structure'] / file.name
        shutil.copyfile(file, target)
        sidecar = file.with_name(file.name + '.meta.json')
        if not sidecar.is_file():
            raise SystemExit(f'build_collection: {file} has no {sidecar.name}')
        shutil.copyfile(sidecar, target.with_name(target.name + '.meta.json'))
        count += 1
    print(f'populate: {count} files under {output}')
    return 0


def _entry_files(folder: str, file: Path) -> list[dict]:
    """The file objects of one entry: the file, or a folder's files in bytewise name order."""
    members = (
        sorted((f for f in file.iterdir() if f.is_file()), key=lambda f: f.name.encode())
        if file.is_dir()
        else [file]
    )
    listed = []
    for member in members:
        fmt = FORMATS.get(member.suffix.lower())
        if fmt is None:
            raise SystemExit(
                f'build_collection: {member} has a format the collection does not hold'
            )
        relative = (
            f'{folder}/{file.name}/{member.name}' if file.is_dir() else f'{folder}/{file.name}'
        )
        listed.append({
            'path': relative,
            'format': fmt,
            'sha256': sha256_of(member),
            'bytes': member.stat().st_size,
        })
    if not listed:
        raise SystemExit(f'build_collection: {file} holds no files')
    return listed


def entries_of(output: Path) -> list[dict]:
    entries = []
    for kind, folder in FOLDERS.items():
        for file in sorted((output / folder).glob('*')):
            # A folder is an entry of several files: a scan's points (data only).
            several = file.is_dir() and kind == 'data'
            if not (file.is_file() or several) or file.name.endswith('.meta.json'):
                continue
            fmt = None if several else FORMATS.get(file.suffix.lower())
            if not several and fmt is None:
                raise SystemExit(
                    f'build_collection: {file} has a format the collection does not hold'
                )
            sidecar = file.with_name(file.name + '.meta.json')
            meta = json.loads(sidecar.read_text()) if sidecar.is_file() else {}
            facts = {}
            if kind in {'structure', 'experiment'} and fmt in {'cif', 'edi'}:
                text = file.read_text(errors='replace')
                facts = structure_facts(text) if kind == 'structure' else experiment_facts(text)
            entry = {'id': meta.get('id', file.stem), 'kind': kind}
            for key in (
                'name',
                'description',
                'formula',
                'elements',
                'space_group',
                'cell',
                'radiation',
                'technique',
                'instrument',
                'facility',
                'source',
                'authors',
                'journal',
                'volume',
                'first_page',
                'year',
                'doi',
                'structures',
            ):
                # What a file says of itself (the X-ray half of a neutron and X-ray case) wins
                # over the case's description.
                own = key in FILE_FACTS and facts.get(key)
                value = facts[key] if own else meta.get(key, facts.get(key))
                if value not in (None, '', []):
                    entry[key] = value
            entry['files'] = _entry_files(folder, file)
            entries.append(entry)
    return entries


def with_case_records(entries: list[dict]) -> list[dict]:
    """Each case's project entry with its case record as ``case`` (edi ADR-0080).

    Readers that do not know the field ignore it, so an installed app reads the index as before.
    """
    sys.path.insert(0, str(ROOT / 'tools/checks'))
    from case_records import records  # noqa: PLC0415 - a sibling tool, imported on use

    by_id = {record['id']: record for record in records(ROOT)}
    for entry in entries:
        if entry['kind'] == 'project' and entry['id'] in by_id:
            entry['case'] = by_id[entry['id']]
    return entries


def index(output: Path) -> int:
    document = {'schema': SCHEMA, 'entries': with_case_records(entries_of(output))}
    ids = [e['id'] for e in document['entries']]
    duplicates = sorted({i for i in ids if ids.count(i) > 1})
    if duplicates:
        raise SystemExit(f'build_collection: repeated ids {duplicates}')
    (output / 'index.json').write_text(json.dumps(document, ensure_ascii=False, indent=1) + '\n')
    print(f'index: {len(ids)} entries written to {output / "index.json"}')
    return 0


# The reader's grammar for a file path inside a collection: segments of letters, digits, '.', '_',
# '~' and '-', each starting with a letter or digit, joined by single slashes; no drive, scheme,
# backslash, percent-encoding, '.' or '..'.
RELATIVE_PATH = re.compile(r'^[A-Za-z0-9][A-Za-z0-9._~-]*(/[A-Za-z0-9][A-Za-z0-9._~-]*)*$')


def _listed_files(entry: dict) -> list[dict]:
    """The entry's file objects whose path is text, whatever shape the rest of the entry has."""
    files = entry.get('files')
    if not isinstance(files, list):
        return []
    return [f for f in files if isinstance(f, dict) and isinstance(f.get('path'), str)]


def _defined_facts(output: Path, entry: dict) -> dict:
    """What the entry's files say of the sample: a structure file, or a project's structures."""
    files = _listed_files(entry)
    if not files or not RELATIVE_PATH.fullmatch(files[0]['path']):
        return {}
    path = output / files[0]['path']
    if not path.is_file():
        return {}
    if entry.get('kind') == 'structure':
        return structure_facts(path.read_text(errors='replace'))
    if entry.get('kind') == 'project' and path.suffix == '.zip':
        try:
            with zipfile.ZipFile(path) as archive:
                texts = [
                    archive.read(name).decode('utf-8', errors='replace')
                    for name in archive.namelist()
                    if '/structures/' in name and name.endswith(('.edi', '.cif'))
                ]
        except (zipfile.BadZipFile, OSError):
            return {}  # its digest or size check reports the damaged file
        return sample_facts(texts)
    return {}


def _entry_problems(output: Path, entry: dict, seen: set) -> list[str]:
    entry_id = entry.get('id')
    where = f'entry {entry_id!r}'
    problems = []
    # Every entry carries its sample's formula and elements where its files define them (the owner,
    # 2026-11-04).
    missing = [key for key in ('formula', 'elements') if not entry.get(key)]
    defined = _defined_facts(output, entry) if missing else {}
    problems.extend(
        f'{where} has no {key} although its files define {"one" if key == "formula" else "them"}'
        for key in missing
        if defined.get(key)
    )
    if not entry_id:
        problems.append('an entry has no id')
    elif not isinstance(entry_id, str):
        problems.append(f'{where} has an id that is not text')
    elif entry_id in seen:
        problems.append(f'{where} appears twice')
    else:
        seen.add(entry_id)
    kind = entry.get('kind')
    if not isinstance(kind, str) or kind not in KINDS:
        problems.append(f'{where} has the kind {kind!r}')
    cell = entry.get('cell')
    if cell is not None and (not isinstance(cell, list) or len(cell) != 6):
        problems.append(f'{where} has a cell without six values')
    files = entry.get('files')
    if not isinstance(files, list) or not files:
        problems.append(f'{where} has no files')
        files = []
    for file in files:
        if not isinstance(file, dict):
            problems.append(f'{where} has a file that is not an object')
            continue
        problems.extend(_file_problems(output, where, file))
    problems.extend(_order_problems(where, _listed_files(entry)))
    return problems


def _order_problems(where: str, files: list[dict]) -> list[str]:
    """An entry of several files is a scan a project links by its file list (edi ADR-0130).

    Its files lie in one folder, with unique names in bytewise ascending order (crysta's scan
    order), each with its sha256.
    """
    if len(files) < 2:
        return []
    paths = [f['path'] for f in files]
    folders = {path.rpartition('/')[0] for path in paths}
    if len(folders) != 1:
        return [f'{where} lists files from more than one folder']
    names = [path.rpartition('/')[2].encode() for path in paths]
    problems = []
    for before, name in zip(names, names[1:], strict=False):
        if not before < name:
            word = 'twice' if before == name else f'out of name order, after {before.decode()}'
            problems.append(f'{where} lists {name.decode()} {word}')
    problems.extend(
        f'{where}: {f["path"]} has no sha256'
        for f in files
        if not (isinstance(f.get('sha256'), str) and re.fullmatch(r'[0-9a-f]{64}', f['sha256']))
    )
    return problems


def _file_problems(output: Path, where: str, file: dict) -> list[str]:
    rel = file.get('path', '')
    if not isinstance(rel, str) or not RELATIVE_PATH.fullmatch(rel):
        return [f'{where}: {rel!r} is not a relative path inside the collection']
    on_disk = output / rel
    try:
        if not on_disk.is_file():
            return [f'{where}: {rel} is missing']
    except OSError as problem:
        return [f'{where}: {rel} cannot be read: {problem}']
    problems = []
    if file.get('sha256') and file['sha256'] != sha256_of(on_disk):
        problems.append(f'{where}: {rel} does not match its sha256')
    if file.get('bytes') is not None and file['bytes'] != on_disk.stat().st_size:
        problems.append(f'{where}: {rel} does not match its size')
    return problems


def _reader_problem(output: Path) -> str:
    """What the core reader, the one parser every interface uses, refuses in the index.

    Empty if nothing. The check never accepts an index the app, the CLI or Python would
    refuse, so it asks that reader rather than restating its rules.
    """
    if edi is None:
        raise SystemExit(
            'check: the edi package (the core reader) is not importable; run the check in the'
            ' project environment'
        )
    try:
        edi.load_collection(str(output))
    except Exception as problem:  # noqa: BLE001 - the reader's message is the finding
        return str(problem)
    return ''


def _index_document(path: Path) -> tuple[dict, list[dict], list[str]]:
    """The index as JSON, its entries array and what is wrong with their shape."""
    problems: list[str] = []
    try:
        document = json.loads(path.read_text(encoding='utf-8'))
    except (ValueError, RecursionError) as problem:  # bad UTF-8 as well as bad JSON
        return {}, [], [f'index.json is not JSON: {problem}']
    if not isinstance(document, dict):
        return {}, [], ['index.json is not an object']
    if document.get('schema') != SCHEMA:
        problems.append(f'schema is {document.get("schema")!r}, not {SCHEMA}')
    entries = document.get('entries')
    if not isinstance(entries, list):
        problems.append('the index has no entries array')
        entries = []
    shaped = [e for e in entries if isinstance(e, dict)]
    unshaped = [e for e in entries if not isinstance(e, dict)]
    problems.extend(f'an entry is not an object: {e!r}' for e in unshaped)
    return document, shaped, problems


def check(output: Path) -> int:
    path = output / 'index.json'
    if not path.is_file():
        print(f'check: {path} is missing', file=sys.stderr)
        return 1
    _, entries, problems = _index_document(path)
    if reader := _reader_problem(output):
        problems.append(f'the core reader refuses the index: {reader}')
    seen: set = set()
    for entry in entries:
        problems.extend(_entry_problems(output, entry, seen))
    listed = {f['path'] for e in entries for f in _listed_files(e)}
    for folder in FOLDERS.values():
        for file in sorted((output / folder).glob('*')):
            missing = file.is_file() and not file.name.endswith('.meta.json')
            if missing and f'{folder}/{file.name}' not in listed:
                problems.append(f'{folder}/{file.name} is not in the index')
    for problem in problems:
        print(f'check: {problem}', file=sys.stderr)
    if not problems:
        print(f'check: {len(seen)} entries, every file present with its hash')
    return 1 if problems else 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest='command', required=True)
    for name in ('populate', 'index', 'check'):
        sub.add_parser(name).add_argument('output', type=Path)
    args = parser.parse_args(argv)
    return {'populate': populate, 'index': index, 'check': check}[args.command](
        args.output.resolve()
    )


if __name__ == '__main__':
    sys.exit(main())
