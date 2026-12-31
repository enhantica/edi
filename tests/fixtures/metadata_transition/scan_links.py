"""Read the LATP scan's template as it was before 26.20 linked the scan to the data collection."""

import hashlib
import re
import shutil
from pathlib import Path

from tests.fixtures.path_keys import repository_key
from tools.testing.project_fixtures import fixed_source_path

ROOT = Path(__file__).resolve().parents[3]
TEMPLATE = 'docs/user/cli/pd-xray-cwl_latp-bm01_scan/project/experiments/bm01.edi'
# The four-pattern case holds the template byte for byte as the scan held it before the link.
HELD = 'docs/user/cli/pd-xray-cwl_latp_scan-4f/project/experiments/bm01.edi'
FIXED_TEMPLATE = ROOT / fixed_source_path(TEMPLATE)
BEFORE = 'd70c266d28e49d234f5390d64c831b47592a9bd56d205b512622cba588fd1249'
AFTER = '52950e8ef63968b460568c1d77ab159a958b95c4b40dce00a7248dcd8ed90ed5'
LINK = re.compile(rb'(?m)^_data_source\.(?:collection_id|digest|bytes|file_count) .*\n')


def previous_bytes(name, data):
    """The linked template's exact bytes map to the template holding latp_312.dat's points."""
    if repository_key(name) != TEMPLATE or hashlib.sha256(data).hexdigest() != AFTER:
        return data
    held = (ROOT / fixed_source_path(HELD)).read_bytes()
    assert hashlib.sha256(held).hexdigest() == BEFORE, (
        'The four-pattern case holds the LATP template as it was before the link'
    )
    unlinked = LINK.sub(b'', data)
    assert len(LINK.findall(data)) == 4 and held.startswith(unlinked), (
        'Linking the LATP scan adds only the four link fields to its template'
    )
    assert held[len(unlinked) :].startswith(b'\nloop_\n_data.two_theta\n'), (
        'Linking the LATP scan removes only the template points'
    )
    return held


def previous_content(data):
    return previous_bytes(TEMPLATE, data)


def held_project(source, target):
    """Stage a copy of the linked LATP project as it held its scan before the link: the template's
    held bytes, and the 73 patterns the case publishes as `scan` in the declared data folder."""
    experiments = Path(target) / 'experiments'
    source = Path(source).resolve()
    templates = {FIXED_TEMPLATE.parents[1], (ROOT / TEMPLATE).parents[1]}
    if source not in templates or not experiments.exists():
        return
    if experiments.is_symlink():
        # Never write through a link into the committed case.
        experiments.unlink()
        shutil.copytree(source / 'experiments', experiments)
    template = experiments / Path(TEMPLATE).name
    template.write_bytes(previous_bytes(TEMPLATE, template.read_bytes()))
    analysis = (Path(target) / 'analysis/analysis.edi').read_text()
    folder = re.search(r'(?m)^_sequential_fit\.data_dir (\S+)$', analysis)
    assert folder and not (Path(target) / folder[1]).exists(), (
        'The linked scan declares its data folder and holds none of its files'
    )
    shutil.copytree(source.parent / 'scan', Path(target) / folder[1])


def source_file(path):
    """Where a staged pattern of the linked LATP scan comes from: its case's `scan` folder."""
    path = Path(path)
    for template in (FIXED_TEMPLATE, ROOT / TEMPLATE):
        if path.parent.resolve() == template.parent.resolve() / 'bm01_scan':
            return template.parents[2] / 'scan' / path.name
    return path
