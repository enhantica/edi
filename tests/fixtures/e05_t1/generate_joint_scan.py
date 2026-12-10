"""Authenticate the declared CoSiO scan and verify its CLI's completed point inventory."""

import argparse
import csv
import fnmatch
import hashlib
import json
import shlex
from pathlib import Path

from tests.fixtures.metadata_transition import microstructure_inputs, schema_six_inputs

ROOT = Path(__file__).resolve().parents[3]
ID = 'pd-neut-cwl_cosio-d20_parametric'
PROJECT = Path('docs/user/cli') / ID / 'project'
OUTPUT = Path(__file__).with_name('joint_scan.json')


def input_bytes(project, file):
    relative = file.relative_to(project)
    data = file.read_bytes()
    if relative.as_posix() in {'analysis/analysis.edi', 'experiments/d20.edi'}:
        name = PROJECT / relative
        data = schema_six_inputs.previous_bytes(name, data, require_current=True)
        return microstructure_inputs.previous_bytes(name, data)
    return data


def declaration(project):
    fields = {
        row[0]: row[1]
        for line in (project / 'analysis/analysis.edi').read_text().splitlines()
        if (row := shlex.split(line, comments=True)) and len(row) == 2 and row[0].startswith('_')
    }
    if fields['_fitting_mode.type'] != 'joint':
        raise ValueError('The CoSiO scan must declare Joint fitting')
    folder = project / fields['_sequential_fit.data_dir']
    pattern = fields['_sequential_fit.file_pattern']
    return {
        'id': ID,
        'project': PROJECT.as_posix(),
        'data_dir': folder.relative_to(project).as_posix(),
        'mode': fields['_fitting_mode.type'],
        'points': sorted(
            file.name
            for file in folder.iterdir()
            if file.is_file() and fnmatch.fnmatchcase(file.name, pattern)
        ),
        'input_sha256': {
            file.relative_to(project).as_posix(): hashlib.sha256(
                input_bytes(project, file)
            ).hexdigest()
            for file in sorted(project.rglob('*'))
            if file.is_file()
        },
    }


def generate(fitted):
    fixture = declaration(ROOT / PROJECT)
    with (fitted / 'analysis/results.csv').open(newline='') as stream:
        published = list(csv.DictReader(stream))
    if sorted(Path(row['file_path']).name for row in published) != fixture['points'] or not all(
        None not in row and row['fit_result.success'] == 'True' for row in published
    ):
        raise ValueError('The native CLI must publish a successful row for every measured point')
    OUTPUT.write_text(json.dumps(fixture, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fitted', type=Path)
    generate(parser.parse_args().fitted)
