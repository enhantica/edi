"""Record the Linux steps of a published release; never read candidate files."""

import json
import subprocess
from pathlib import Path

import yaml

from tests.system.py.ci_shipped_cadence import linux_steps, steps_by_job

ROOT = Path(__file__).resolve().parents[3]
SOURCE = 'e5a3178b29fdc5535a5df3017e55104ff2d28046:.github/workflows/ci.yml'  # 26.20
ROUTES = {'night': {'scheduled': True}, 'by hand': {}, 'release': {'release': True}}


def main():
    source = subprocess.check_output(['git', 'show', SOURCE], cwd=ROOT, text=True)
    workflow = yaml.safe_load(source)
    routes = {
        name: steps_by_job(linux_steps(workflow, 'workflow_dispatch', **settings))
        for name, settings in ROUTES.items()
    }
    first, *others = routes.values()
    assert all(other == first for other in others), 'The three full routes run the same steps'
    snapshot = {
        'source': SOURCE,
        'role': "Regression pin: the Linux steps of release 26.20's full routes",
        'routes': list(ROUTES),
        'jobs': first,
    }
    Path(__file__).with_name('edi-cutover-linux.json').write_text(
        json.dumps(snapshot, indent=2, sort_keys=True) + '\n',
    )


if __name__ == '__main__':
    main()
