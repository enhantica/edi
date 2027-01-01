"""Exact registered inputs for the archived ChatGPT fitting requests."""

import hashlib
import json
from pathlib import Path

CAPTURES = Path(__file__).resolve().parent
# The recordings keep the examples they were made from; the catalogue's own examples go on changing.
CATALOGUE = CAPTURES.parents[1] / 'fixtures/projects'
FIT_OUTPUTS = {'analysis/results.csv', 'analysis/results_experiments.csv'}


def project_inventory(path):
    return {
        file.relative_to(path).as_posix(): file.read_bytes()
        for file in path.rglob('*')
        if file.is_file()
    }


def input_digest(files):
    inventory = {
        name: hashlib.sha256(payload).hexdigest()
        for name, payload in files.items()
        if name not in FIT_OUTPUTS
    }
    encoded = json.dumps(inventory, separators=(',', ':'), sort_keys=True).encode()
    return hashlib.sha256(encoded).hexdigest()


def project_files(case):
    """Supply only an input whose complete fit inventory matches the recorded capture."""
    manifest = json.loads((CAPTURES / 'capture-manifest.json').read_text(encoding='utf-8'))
    if manifest['cases'].get(case, {}).get('chatgpt') != 'required':
        return {}
    capture = json.loads((CAPTURES / case / 'chatgpt.json').read_text(encoding='utf-8'))
    if (capture['case'], capture['provider'], capture['edi_revision']) != (
        case,
        'chatgpt',
        manifest['chatgpt']['edi_revision'],
    ):
        return {}
    files = project_inventory(CATALOGUE / case / 'project')
    files.update(project_inventory(CAPTURES / case / 'capture-inputs'))
    if 'project.edi' not in files or input_digest(files) != capture['fixture_digest']:
        return {}
    return files
