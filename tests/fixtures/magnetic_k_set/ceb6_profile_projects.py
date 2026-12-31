"""Exact disposable projects for the two archived CeB6 FullProf comparisons."""

from pathlib import Path

ROOT = Path(__file__).with_name('ceb6-profile')
PROFILES = ('npr5-only', 'npr5-asymmetry-off')


def project_files(name):
    if name not in PROFILES:
        return {}
    base = ROOT / 'project'
    return {
        **{
            path.relative_to(base).as_posix(): path.read_bytes()
            for path in base.rglob('*')
            if path.is_file()
        },
        'experiments/d20.edi': (ROOT / f'{name}.edi').read_bytes(),
    }


def stage(tmp_path, profile):
    root = tmp_path / profile
    for name, content in project_files(profile).items():
        target = root / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
    return root
