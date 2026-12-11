"""Frozen historical inputs and a pre-rename reference capture."""

import argparse
import hashlib
import json
import re
import tempfile
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

import edi
import numpy as np

HERE = Path(__file__).parent
VERSIONS = ('v1', 'v2', 'v3', 'v4', 'v5')
SCHEMA_FIVE = HERE.parent / 'project_schema_history'


def project_files(name):
    if name not in VERSIONS:
        return {}
    if name == 'v5':
        root = SCHEMA_FIVE / name
        files = {
            path.relative_to(root).as_posix(): path.read_bytes()
            for path in sorted(root.rglob('*'))
            if path.is_file()
        }
        published = json.loads((SCHEMA_FIVE / 'source.json').read_text())
        assert input_digests(files) == published['cases'][name]['files'], (
            'Schema five uses the byte-exact historical DREAM project'
        )
        return files
    with ZipFile(HERE / 'projects.zip') as archive:
        return {
            path.removeprefix(name + '/'): archive.read(path)
            for path in archive.namelist()
            if path.startswith(name + '/')
        }


def input_digests(files):
    return {path: hashlib.sha256(data).hexdigest() for path, data in files.items()}


def model_values(project):
    return [
        [
            p.name,
            p.value,
            p.uncertainty,
            p.free,
            p.user_constrained,
            p.start_value,
            p.start_uncertainty,
        ]
        for p in project.parameters
    ]


def relation_state(project):
    return {
        'aliases': {row.id: row.parameter_unique_name for row in project.analysis.aliases},
        'constraints': {
            row.id: [row.expression, row.enabled] for row in project.analysis.constraints
        },
    }


def observations(experiment):
    data = experiment.data
    return data.axis(), data.intensity_meas, data.intensity_meas_su, data.intensity_calc


def readonly_v1_transcription(root):
    # The reference executable predates the v1 adapter. Change only the known TOF suffixes
    # and version markers in its scratch input, retaining the source sample and fitting problem.
    for path in root.rglob('*.edi'):
        text = path.read_text().replace('_edi.schema_version 1', '_edi.schema_version 3')
        text = re.sub(r'(broad_(?:gauss|lorentz)_(?:size|strain))_[gl]\b', r'\1', text)
        path.write_text(text)


def _capture(project, name, reference, profiles):
    source = reference['projects'][name]
    source['parameters'] = model_values(project)
    source['relations'] = relation_state(project)
    project.analysis.calculate()
    for experiment in project.experiments:
        for column, values in zip(
            ('axis', 'meas', 'su', 'calculated'), observations(experiment), strict=True
        ):
            profiles[f'{name}/{experiment.name}/{column}'] = values.copy()
    result = project.analysis.fit()
    source['fit'] = {
        'values': result.values,
        'reduced_chi_square': result.reduced_chi_square,
        'converged': result.converged,
    }
    for experiment in project.experiments:
        profiles[f'{name}/{experiment.name}/fit'] = experiment.data.intensity_calc.copy()
    print(name, len(source['parameters']), len(result.values), result.converged, flush=True)


def _pack(sources):
    with ZipFile(HERE / 'projects.zip', 'w', compression=ZIP_DEFLATED) as archive:
        for name in VERSIONS[:-1]:
            root = sources / name
            for path in sorted(root.rglob('*.edi')):
                entry = ZipInfo(f'{name}/{path.relative_to(root).as_posix()}')
                entry.compress_type = ZIP_DEFLATED
                archive.writestr(entry, path.read_bytes())


def capture(sources):
    _pack(sources)
    reference = {
        'kind': 'pre-rename regression pin',
        'edi_build': edi.__build_commit__,
        'projects': {},
    }
    profiles = {}
    with tempfile.TemporaryDirectory() as temp:
        for name in VERSIONS:
            files = project_files(name)
            project = Path(temp) / name
            project.mkdir()
            for relative, data in files.items():
                target = project / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(data)
            if name == 'v1':
                readonly_v1_transcription(project)
            reference['projects'][name] = {
                'inputs': input_digests(files),
                'experiments': sorted(
                    path.stem for path in (project / 'experiments').glob('*.edi')
                ),
            }
            _capture(edi.Project.load(project), name, reference, profiles)
    (HERE / 'reference.json').write_text(json.dumps(reference, indent=2, allow_nan=False) + '\n')
    np.savez_compressed(HERE / 'profiles.npz', **profiles)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sources', type=Path)
    capture(parser.parse_args().sources.resolve())
