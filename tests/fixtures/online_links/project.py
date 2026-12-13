"""Stage the same measured points as a copied folder and as a serialized online scan."""

import hashlib
import shutil
from pathlib import Path

from tests.fixtures.scan_lifecycle.prepare import prepare

SCAN = 'scans/d20'
ENTRY = 'd20-fixture'
NAMES = ('p001.xye', 'p002.xye', 'p003.xye')
FIXTURE = Path(__file__).parent


def digest(body):
    return hashlib.sha256(body).hexdigest()


def file_list_digest(files):
    return digest(
        ''.join(f'{name}\t{digest(body)}\n' for name, body in sorted(files.items())).encode()
    )


def cubic_lbco(length):
    source = FIXTURE.parent / 'online_sources/easydiffraction/structures/lbco.cif'
    return source.read_bytes().replace(b'3.88\n', str(length).encode() + b'\n')


def scan_project(destination, *, template=NAMES[1], pattern='*', reverse=False):
    prepare(destination, 3)
    source = destination / 'experiments/d20_scan'
    members = {
        name: path.read_bytes()
        for name, path in zip(NAMES, sorted(source.glob('*.dat')), strict=True)
    }
    shutil.rmtree(source)
    analysis = destination / 'analysis/analysis.edi'
    text = analysis.read_text().split('loop_\n_sequential_fit_extract.id', 1)[0]
    text = text.replace('experiments/d20_scan', SCAN).replace('*.dat', pattern)
    text = text.replace(
        '_sequential_fit.reverse false', f'_sequential_fit.reverse {str(reverse).lower()}'
    )
    if template is not None:
        text += f'_sequential_fit.template_file {template}\n'
    analysis.write_text(text)
    return members


def write_members(destination, members):
    folder = destination / SCAN
    folder.mkdir(parents=True)
    for name, body in members.items():
        (folder / name).write_bytes(body)


def link_experiment(destination, **tags):
    experiment = destination / 'experiments/d20.edi'
    text = experiment.read_text()
    start = text.index('loop_\n_data.two_theta\n')
    end = text.index('\nloop_\n', start + len('loop_\n'))
    text = text[:start] + text[end:]
    text += '\n' + ''.join(f'_data_source.{key} {value}\n' for key, value in tags.items())
    experiment.write_text(text)


def tag_value(destination, tag):
    for path in destination.rglob('*.edi'):
        for line in path.read_text().splitlines():
            tokens = line.split(maxsplit=1)
            if tokens and tokens[0] == tag:
                return tokens[1].strip('"\'')
    return None
