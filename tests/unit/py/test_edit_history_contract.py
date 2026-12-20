"""One history writer and a byte comparison that preserves scientific content."""

import re
from pathlib import Path

from tests.fixtures.edit_history.generate import saved_bytes

ROOT = Path(__file__).resolve().parents[3]


def test_app_call_sites_do_not_maintain_the_legacy_undo_stack():
    sources = (ROOT / 'app/src').rglob('*')
    locations = [
        path.relative_to(ROOT).as_posix()
        for path in sources
        if path.suffix in {'.cpp', '.hpp'}
        and re.search(r'\bundo_history_\b', path.read_text(encoding='utf-8'))
    ]
    assert not locations, (
        'The core edit door owns history. App call sites may no longer keep the legacy stack: '
        + ', '.join(locations)
    )


def test_saved_byte_comparison_ignores_only_declared_timestamps(tmp_path):
    project = tmp_path / 'project.edi'
    opaque = tmp_path / 'measured.dat'
    original = (
        b'_metadata.created "day 1"\n'
        b'_metadata.last_modified "day 2"\n'
        b'_metadata.timestamp "day 3"\n'
        b'_other.timestamp "day 4"\n'
        b'_instrument.setup_wavelength 1.494(2)\n'
    )
    project.write_bytes(original)
    opaque.write_bytes(b'1 2 0.1\r\n')
    expected = saved_bytes(tmp_path)
    project.write_bytes(original.replace(b'day 1', b'day 5').replace(b'day 3', b'day 6'))
    assert saved_bytes(tmp_path) == expected, 'Only the project timestamp fields vary across saves'
    project.write_bytes(original.replace(b'day 4', b'day 5'))
    assert saved_bytes(tmp_path) != expected, 'Another category timestamp is a material byte'
    project.write_bytes(original.replace(b'1.494(2)', b'1.494'))
    assert saved_bytes(tmp_path) != expected, 'A vanished uncertainty is a material byte'
    project.write_bytes(original.replace(b'\n', b'\r\n'))
    assert saved_bytes(tmp_path) != expected, 'Non-timestamp line endings stay exact'
    project.write_bytes(original)
    opaque.write_bytes(b'1 2 0.1\n')
    assert saved_bytes(tmp_path) != expected, 'Opaque measured file bytes remain exact'
