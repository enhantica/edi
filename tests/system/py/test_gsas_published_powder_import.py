"""Read back the APS publisher's original powder GPX inputs through the public API."""

import hashlib
import json
import math
import re
import tarfile
from pathlib import Path

import edi
import numpy as np
import pytest

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures/gsas_published/jobs.tar.gz'
SIMPLE_MAGNETIC = 'SimpleMagnetic/data/'
MULTIPLIER_REFUSAL = r'invalid GSAS-II constraint multiplier'
CASES = (
    ('Magnetic-I/data/LaCaMnO3 base.gpx', None),
    ('Magnetic-I/data/LaMnO3 base.gpx', None),
    ('Magnetic-III/data/Ba6Co6.gpx', None),
    ('Magnetic-IV/data/PrSrMnO3.gpx', None),
    ('Magnetic-IV/data/PrSrMnO3 - Copy.gpx', None),
    ('Magnetic-IV/data/RT PrSrMnO3.gpx', None),
    ('Magnetic-V/data/Mn3O4 10K.gpx', None),
    ('RigidBody/data/distort1.gpx', None),
    (SIMPLE_MAGNETIC + 'LaCaMnO3.gpx', None),
    (SIMPLE_MAGNETIC + 'LaCaMnO3 bbb.gpx', None),
    (SIMPLE_MAGNETIC + 'LaCaMnO3 brr.gpx', MULTIPLIER_REFUSAL),
    (
        SIMPLE_MAGNETIC + 'LaCaMnO3 rbr.gpx',
        r'GPX occupancy or Uiso is outside the .*model domain',
    ),
    (SIMPLE_MAGNETIC + 'LaCaMnO3 rrb.gpx', MULTIPLIER_REFUSAL),
    (SIMPLE_MAGNETIC + 'LaMnO3-try1.gpx', MULTIPLIER_REFUSAL),
    ('references/pbso4-cw/starting.gpx', None),
)


@pytest.fixture(scope='module')
def published_jobs():
    with tarfile.open(FIXTURE, mode='r:gz') as archive:
        provenance = json.loads(archive.extractfile('provenance.json').read())
        assert provenance['gsas_ii'] == '46b3d7b541d344f9506848c37b35737b1a87ddac', (
            'The saved values come from the approved GSAS-II engine revision'
        )
        assert provenance['tutorials'] == '494c2700cde7c92591e328fdce1515c662cf11ab', (
            'The inputs come from the pinned APS tutorial source'
        )
        lock = Path(__file__).resolve().parents[3] / 'tools/deps/gsas-ii/pixi.lock'
        assert provenance['lock_sha256'] == hashlib.sha256(lock.read_bytes()).hexdigest(), (
            'The target reader used the committed GSAS-II environment'
        )
        assert {name for name in archive.getnames() if name.endswith('.gpx')} == {
            source for source, _ in CASES
        }, 'The fixture includes every named publisher job exactly once'
        return {
            source: (
                archive.extractfile(source).read(),
                json.loads(archive.extractfile(f'{source}.json').read()),
            )
            for source, _ in CASES
        }


def native_rounding(value):
    """The last saved digit for a value without s.u. under edi ADR-0098."""
    return 0.5 * 10 ** (math.floor(math.log10(abs(value))) - 5) if value else 0


def compare_structure(structure, phase, magnetic, *, neutron, persisted):
    cell_names = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
    cell = [getattr(structure.cell, key).value for key in cell_names]
    for actual, expected, key in zip(cell, phase['cell'][:6], cell_names, strict=True):
        tolerance = 1e-4 if key.startswith('angle') else 1e-5
        if persisted:
            tolerance = max(tolerance, native_rounding(expected))
        assert actual == pytest.approx(expected, rel=0, abs=tolerance), (
            'The cell parameter agrees with the GSAS-II value: ' + key
        )
    atoms = {atom.id: atom for atom in structure.atom_sites}
    assert set(atoms) == {atom['id'] for atom in phase['atoms']}, (
        'The imported phase retains every GSAS-II nuclear site'
    )
    for site in phase['atoms']:
        atom = atoms[site['id']]
        gsas_species = site['species']
        if neutron:
            gsas_species = re.sub(r'[+-]\d+$', '', gsas_species)
        else:
            gsas_species = re.sub(r'([+-])(\d+)$', r'\2\1', gsas_species)
        assert atom.type_symbol == gsas_species, 'The chemical scattering species stays attached'
        for axis, target in zip('xyz', site['xyz_occ'][:3], strict=True):
            actual = getattr(atom, f'fract_{axis}').value
            delta = actual - target
            assert delta == pytest.approx(round(delta), abs=1e-5), (
                'Each fractional coordinate agrees up to a lattice translation'
            )
        assert atom.occupancy.value == pytest.approx(site['xyz_occ'][3], abs=1e-4), (
            'Site occupancy agrees with the GSAS-II file'
        )
        if site['adp_kind'] == 'I':
            assert atom.adp_iso.value == pytest.approx(site['uiso'], abs=1e-5), (
                'Isotropic displacement is preserved in square angstroms'
            )
    moments = {
        row.id: [getattr(row, f'crystalaxis_{axis}').value for axis in 'xyz']
        for row in structure.atom_site_moment
    }
    wanted = magnetic['moments'] if magnetic else {}
    assert moments.keys() == wanted.keys(), 'The magnetic phase attaches to the matching sites'
    for name in wanted:
        np.testing.assert_allclose(
            moments[name],
            wanted[name],
            rtol=1e-6,
            atol=1e-6,
            err_msg=f'The three published magnetic components at {name} are preserved',
        )


def compare_widths(profile, bank, *, persisted):
    values = bank['instrument']
    if bank['type'] == 'PNT':
        expected = {
            'rise_alpha_1': values.get('alpha', 0),
            'decay_beta_0': values.get('beta-0', 0),
            'decay_beta_1': values.get('beta-1', 0),
            **{f'broad_gauss_sigma_{i}': values.get(f'sig-{i}', 0) for i in range(3)},
            **{f'broad_lorentz_gamma_{i}': values.get(key, 0) for i, key in enumerate('ZXY')},
        }
    else:
        expected = {
            f'broad_gauss_{key.lower()}': values.get(key, 0) * (8 * math.log(2) / 10000)
            for key in 'UVW'
        }
        expected.update({
            'broad_lorentz_x': values.get('Y', 0) / 100,
            'broad_lorentz_y': values.get('X', 0) / 100,
            'broad_lorentz_z': values.get('Z', 0) / 100,
        })
    for name, value in expected.items():
        tolerance = max(1e-12, native_rounding(value)) if persisted else 1e-12
        assert getattr(profile, name).value == pytest.approx(value, rel=1e-6, abs=tolerance), (
            'The converted GSAS-II profile width agrees for ' + name
        )


def compare_instrument(experiment, bank, *, persisted):
    data = experiment.data
    source = bank['instrument']
    if bank['type'] == 'PNT':
        axis = data.time_of_flight
        tags = {
            'difC': 'calib_d_to_tof_linear',
            'difA': 'calib_d_to_tof_quadratic',
            'Zero': 'calib_d_to_tof_offset',
            '2-theta': 'setup_twotheta_bank',
        }
    else:
        axis = data.two_theta
        tags = {
            'Lam': 'setup_wavelength',
            'Lam1': 'setup_wavelength',
            'Lam2': 'setup_wavelength_2',
            'I(L2)/I(L1)': 'setup_wavelength_2_to_1_ratio',
            'Zero': 'calib_twotheta_offset',
        }
    for key in tags.keys() & source.keys():
        value = source[key]
        tolerance = max(1e-10, native_rounding(value)) if persisted else 1e-10
        assert getattr(experiment.instrument, tags[key]).value == pytest.approx(
            value, rel=1e-6, abs=tolerance
        ), 'The saved wavelength or calibration parameter is preserved: ' + key
    x, counts, weights = np.asarray(bank['observations']).T
    np.testing.assert_array_equal(
        axis, x, err_msg='The full published observation grid is preserved'
    )
    np.testing.assert_array_equal(
        data.intensity_meas, counts, err_msg='All published counts are kept'
    )
    np.testing.assert_allclose(
        np.asarray(data.intensity_meas_su)[weights > 0],
        1 / np.sqrt(weights[weights > 0]),
        rtol=1e-6,
        err_msg='GSAS-II inverse variances become native standard uncertainties',
    )
    kept = (x >= experiment.data_range.x_min) & (x <= experiment.data_range.x_max)
    for lower, upper in experiment.excluded_regions:
        kept &= (x < lower) | (x > upper)
    np.testing.assert_array_equal(
        np.flatnonzero(kept),
        bank['fitted'],
        err_msg='The same published rows are selected for fitting',
    )


def present_scale(bank, source):
    """The factor from the saved scale to the one GSAS-II has used since revision 4919 (ADR-0097).

    GSAS-II's notice for that revision: a 0.001 degree step gives a tenth of the old scale, so the
    factor is the step in hundredths of a degree. Of these jobs only PbSO4 was saved later, and a
    time-of-flight scale did not change.
    """
    if bank['type'] == 'PNT' or source.startswith('references/'):
        return 1
    x = [row[0] for row in bank['observations']]
    return 100 * (x[-1] - x[0]) / (len(x) - 1)


def compare_scales(exp, bank, structures, phases, source, *, persisted):
    links = {link.structure_id: link for link in exp.linked_structures}
    active = [phase for phase in phases if phase['name'] in bank['phase_scales']]
    assert len(links) == len(active), (
        'The native experiment retains its active nuclear phase links'
    )
    for phase, structure in zip(phases, structures, strict=True):
        if phase not in active:
            continue
        ph_scale, ph_free = bank['phase_scales'][phase['name']]
        hist_scale, hist_free = bank['sample_scale']
        volume_factor = phase['cell'][6] * (1 if bank['type'] == 'PNT' else 100)
        link = links[structure.name].scale
        expected = hist_scale * present_scale(bank, source) * ph_scale / volume_factor
        tolerance = native_rounding(expected) if persisted else 0
        assert link.value == pytest.approx(expected, rel=1e-6, abs=tolerance), (
            'The active scale is the histogram and phase scales by the present rule of GSAS-II'
        )
        if len(active) == 1:
            assert bool(link.free) is (hist_free or ph_free), (
                'A free scaling direction remains free for the sole active phase'
            )


def compare_saved_model(project, reference, *, persisted=False):
    structures = list(project.structures)
    experiments = list(project.experiments)
    nuclear = [p for p in reference['phases'] if p['type'] == 'nuclear']
    magnetic = {
        p['name'].removesuffix(' mag'): p for p in reference['phases'] if p['type'] == 'magnetic'
    }
    assert len(structures) == len(nuclear), 'Only corresponding magnetic/nuclear copies are folded'
    assert len(experiments) == len(reference['banks']), 'Every published powder bank is retained'
    neutron = all(bank['type'] in {'PNC', 'PNT'} for bank in reference['banks'])
    for structure, phase in zip(structures, nuclear, strict=True):
        compare_structure(
            structure, phase, magnetic.get(phase['name']), neutron=neutron, persisted=persisted
        )
    for exp, bank in zip(experiments, reference['banks'], strict=True):
        compare_instrument(exp, bank, persisted=persisted)
        compare_widths(exp.instrument_profile, bank, persisted=persisted)
        compare_scales(exp, bank, structures, nuclear, reference['source'], persisted=persisted)


@pytest.mark.parametrize(('source', 'refusal'), CASES, ids=[s for s, _ in CASES])
def test_gsas_published_powder_job_reads_back(tmp_path, published_jobs, source, refusal):
    raw, reference = published_jobs[source]
    path = tmp_path / Path(source).name
    path.write_bytes(raw)
    assert (
        reference['source'] == source and hashlib.sha256(raw).hexdigest() == reference['sha256']
    ), 'The saved target values are bound to the verified GPX fixture bytes'
    try:
        project = edi.Project.load(path)
    except edi.IoError as error:
        if refusal is None or re.search(refusal, str(error)) is None:
            raise
        return
    compare_saved_model(project, reference)
    project.save_as(tmp_path / 'saved')
    compare_saved_model(
        edi.Project.load(tmp_path / 'saved/project.edi'), reference, persisted=True
    )
