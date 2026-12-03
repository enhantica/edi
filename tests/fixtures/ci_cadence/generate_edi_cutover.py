"""Freeze Linux workflow commands from the merged CI cutover."""

import argparse
import json
import subprocess
from pathlib import Path

import yaml

from tests.system.py.ci_shipped_cadence import linux_gate_fingerprints

ROOT = Path(__file__).resolve().parents[3]
SOURCE = '8b408344:.github/workflows/ci.yml'
ROUTES = {
    'pull_request': ('pull_request', False),
    'push': ('push', False),
    'schedule': ('schedule', False),
    'workflow_dispatch': ('workflow_dispatch', False),
    'release': ('workflow_dispatch', True),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--platform-workflow', type=Path)
    args = parser.parse_args()
    source = subprocess.check_output(['git', 'show', SOURCE], cwd=ROOT, text=True)
    workflow = yaml.safe_load(source)
    snapshot = {
        'source': SOURCE,
        'role': 'Regression pin for the reachable Linux commands of the merged CI cutover',
        'routes': {
            label: linux_gate_fingerprints(workflow, event, release=release)
            for label, (event, release) in ROUTES.items()
        },
    }
    if args.platform_workflow:
        candidate = yaml.safe_load(args.platform_workflow.read_text())
        snapshot['platform_role'] = (
            'Regression pin for the consolidated Linux job under the platform CI design'
        )
        snapshot['platform_routes'] = {
            label: linux_gate_fingerprints(candidate, event, release=release)['linux {}']
            for label, (event, release) in ROUTES.items()
        }
    Path(__file__).with_name('edi-cutover-linux.json').write_text(
        json.dumps(snapshot, indent=2, sort_keys=True) + '\n',
    )


if __name__ == '__main__':
    main()
