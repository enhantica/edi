"""Independent WISH modes and capture custody before the powder calculation."""

import hashlib
import json
import re

import edi as crysta
import numpy as np
import pytest

from tests.fixtures.symmetry_mode_fitting import capture_wish
from tests.fixtures.symmetry_mode_fitting import wish_reference as ref


def capture_digest(path):
    with path.open('rb') as capture:
        return hashlib.file_digest(capture, 'sha256').hexdigest()


def test_wish_fullprof_inputs_and_outputs_retain_their_capture_digests():
    manifest = json.loads((ref.ROOT / 'manifest.json').read_text())
    for name, digest in manifest['files'].items():
        assert capture_digest(ref.ROOT / name) == digest, (
            'WISH mode-reference inputs and outputs retain their independent capture bytes'
        )
    assert manifest['version'] == '8.50 - Jun2026-ILL JRC', (
        'The WISH reference identifies the executable that produced its amplitudes'
    )

    bank_manifest = json.loads((ref.FIXED_PROFILES / 'manifest.json').read_text())
    assert bank_manifest['frozen_control_sha256'] == manifest['files']['fixed/input.pcr'], (
        'The one-pattern profiles originate from the frozen four-bank control'
    )
    assert [row['pattern'] for row in bank_manifest['profiles']] == list(range(1, 5)), (
        'The WISH manifest identifies one independent capture for each PCR pattern'
    )
    frozen = (ref.ROOT / 'fixed/input.pcr').read_text()
    for row in bank_manifest['profiles']:
        control = capture_wish.bank_capture_control(frozen, row['pattern'])
        assert hashlib.sha256(control.encode()).hexdigest() == row['input_sha256'], (
            'Each fixed WISH bank retains the exact generated FullProf control bytes'
        )
        profile = ref.FIXED_PROFILES / row['profile']
        assert capture_digest(profile) == row['profile_sha256'], (
            'Each fixed WISH bank retains its independent FullProf profile bytes'
        )


def test_wish_profiles_are_fixed_and_the_fit_reports_mode_uncertainties():
    counts = re.findall(
        r'No. of fitted parameters:\s*(\d+)', (ref.ROOT / 'fixed/wish.sum').read_text()
    )
    assert counts, 'FullProf reports its varied-parameter count for the WISH capture'
    assert all(int(value) == 0 for value in counts), (
        'The WISH fixed-amplitude intensity reference varies no parameter'
    )
    targets = ref.amplitudes()
    assert len(targets) == 18, 'The independent WISH fit has eighteen magnetic amplitudes'
    assert sum(v['su'] > 0 for v in targets.values()) == 14, (
        'The WISH fit supplies eighteen amplitudes and fourteen free-mode uncertainties'
    )
    for bank in ref.BANKS:
        assert len(ref.magnetic_windows(bank)) == 2, (
            'Each independent WISH bank supplies two indexed magnetic peak windows'
        )
        data = ref.profile(bank)
        assert data.ndim == 2, 'The independent WISH profile is a numeric row table'
        assert data.shape[1] == 5, 'The independent WISH profile retains all five columns'
        assert len(data) > 1000, 'Every WISH bank retains its complete calculated-profile columns'
        assert np.all(np.isfinite(data)), 'The independent WISH profile has finite values'
        assert np.count_nonzero(data[:, 2]) > 1000, (
            'Every WISH reference bank contains a finite nonzero calculated pattern'
        )


def test_wish_native_basis_is_the_independent_fullprof_transcription():
    assert (ref.ROOT / 'magnetic.edi').read_text() == ref.magnetic_input(), (
        'The native WISH input is generated only from FullProf input and printed basis vectors'
    )
    structure = crysta.StructureFactory.from_cif_str((ref.ROOT / 'magnetic.edi').read_text())
    parameters = [
        p for p in structure.parameters if p.name == 'value' and p.units == 'bohr_magnetons'
    ]
    assert len(parameters) == 18, (
        'The full WISH basis becomes eighteen ordinary amplitude parameters'
    )
    expected = np.asarray([v['value'] for v in ref.amplitudes().values()]) * ref.amplitude_scales()
    assert [p.value for p in parameters] == pytest.approx(expected, rel=1e-7, abs=1e-7), (
        'The WISH amplitudes undo FullProf reference-cell and cell-norm conventions explicitly'
    )


def test_wish_mode_moments_equal_fullprof_at_its_fitted_amplitudes():
    structure = crysta.StructureFactory.from_cif_str((ref.ROOT / 'magnetic.edi').read_text())
    section = (
        (ref.ROOT / 'fit/wish.sum')
        .read_text()
        .split('Atom        Mx     sMx       My     sMy       Mz     sMz       M        sM', 1)[1]
    )
    expected = {}
    for line in section.splitlines():
        fields = line.split()
        if len(fields) == 9 and re.fullmatch(r'(?:Ho[12]|Cu)_[12]', fields[0]):
            expected[fields[0]] = [float(fields[i]) for i in (1, 3, 5)]
        elif expected and 'Magnetization' in line:
            break
    assert len(expected) == 6, 'The independent WISH summary supplies every magnetic-site moment'
    actual = {
        m.id: [m.crystalaxis_x.value, m.crystalaxis_y.value, m.crystalaxis_z.value]
        for m in structure.atom_site_moment
    }
    for label, moment in expected.items():
        assert actual[label] == pytest.approx(moment, abs=6e-5), (
            'Mode-derived WISH moments match FullProf to its printed component precision'
        )
