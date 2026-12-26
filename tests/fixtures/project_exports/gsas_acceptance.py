"""Reproduce the expanded GSAS-II export checks from separately authored jobs.

From edi's root, run this module with the pinned GSAS-II Python, passing the
edi Python executable, a scratch output directory, and the two product commits.
The native subprocess only prepares the candidate and calculates the native
project. GSAS-II constructs the comparison job itself before running either
GPX at zero cycles. The receipt gives the outcome and array hashes per bank.
"""

import argparse
import hashlib
import json
import math
import os
import subprocess
import sys
from pathlib import Path

import numpy as np

from tests.fixtures.project_exports import powder

CASES = ('two-tof', 'segments', 'magnetic', 'mixed-widths', 'xray', 'xray-geometry')
SEGMENTS = ((15, 500), (60, 540), (105, 520))
SAME_JOB_LIMIT = 1e-4
CONVERSION_LIMIT = 0.01
COSIO = Path('docs/user/cli/pd-neut-cwl_cosio-d20_2k/project/structures/cosio.edi')
COSIO_CELL = (10.3081, 6.00219, 4.78739)
COSIO_ATOMS = (
    ('Co1', 'Co', 0, 0, 0, 0.269),
    ('Co2', 'Co', 0.2809, 0.25, 0.9836, 0.269),
    ('Si', 'Si', 0.0933, 0.25, 0.4278, 0.466),
    ('O1', 'O', 0.0896, 0.25, 0.773, 0.778),
    ('O2', 'O', 0.4478, 0.25, 0.2179, 0.642),
    ('O3', 'O', 0.1639, 0.0321, 0.2805, 0.917),
)
SIZE_L, SIZE_G = 0.01, 0.000025
STRAIN_L, STRAIN_G = 0.057296, 0.0001
XRAY_GEOMETRY = {
    '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
    '_instrument_profile.asym_fcj_sl': 0.01,
    '_instrument_profile.asym_fcj_dl': 0.01,
    '_instrument.calib_twotheta_offset': 0.03,
    '_instrument.calib_sample_displacement': -0.0263429,
}
MASK = (
    'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
    '1 10 11.95\n2 30 31\n3 90.05 110\n'
)


def native_segment(directory):
    sections = 'loop_\n_background.id\n_background.position\n_background.intensity\n' + ''.join(
        f'{index} {x} {y}\n' for index, (x, y) in enumerate(SEGMENTS, 1)
    )
    text = powder.experiment_text(
        'neutron',
        sections=sections,
        background='',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
    ).replace('loop_\n_background.id\n_background.order\n_background.coef\n\n', '')
    uiso = powder.ATOMS[0][3]
    structure = powder.phase_text().replace(f'{uiso} Uiso', f'{uiso}() Uiso', 1)
    source = powder.write_project(directory, experiment=text, structure=structure)
    write_tie(source, 'salt.atom_site.Cl1.adp_iso', 'salt.atom_site.Na1.adp_iso', 0.9 / 1.1)
    return source


def write_tie(directory, dependent, independent, multiplier):
    folder = directory / 'analysis'
    folder.mkdir()
    (folder / 'analysis.edi').write_text(
        '_edi.schema_version 3\n\n'
        'loop_\n_alias.id\n_alias.parameter_unique_name\n'
        f'target {dependent}\nsource {independent}\n\n'
        f'loop_\n_constraint.expression\n"target = {multiplier} * source"\n'
    )


def native_tof(directory):
    overrides = {'_instrument_profile.broad_gauss_sigma_1': '30()'}
    text = powder.experiment_text('tof', overrides=overrides)
    source = powder.write_project(directory, 'tof', experiment=text)
    second = powder.experiment_text(
        'tof',
        'bank2',
        links='salt 0.4',
        overrides={'_instrument.setup_twotheta_bank': 90},
    )
    (source / 'experiments/bank2.edi').write_text(second)
    write_tie(
        source,
        'bank2.instrument_profile.broad_gauss_sigma_1',
        'bank.instrument_profile.broad_gauss_sigma_1',
        1,
    )
    return source


def native_magnetic(directory):
    structure = (
        COSIO
        .read_text(encoding='utf-8')
        .replace('data_cosio', 'data_salt', 1)
        .replace('Co Co2+ dipole 0()', 'Co Co2+ dipole 0', 1)
    )
    for name, wavelength in [('bank', 2.4), ('bank2', 1.9)]:
        text = powder.experiment_text(
            'neutron',
            name,
            links='salt 0.4() manual 1.6',
            overrides={'_instrument.setup_wavelength': wavelength},
        ).replace(
            '_linked_structure.scale\n',
            '_linked_structure.scale\n_linked_structure.magnetic_d_min_mode\n'
            '_linked_structure.magnetic_d_min\n',
        )
        if name == 'bank':
            powder.write_project(directory, experiment=text, structure=structure)
        else:
            (directory / 'experiments/bank2.edi').write_text(text)
    return directory


def native_mixed(directory):
    sections = (
        'loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
        '_microstructure.size_lorentz\n_microstructure.size_gauss\n'
        '_microstructure.strain_model\n_microstructure.strain_lorentz\n'
        f'_microstructure.strain_gauss\nsecond isotropic {SIZE_L} {SIZE_G} '
        f'isotropic {STRAIN_L} {STRAIN_G}\n'
    )
    text = powder.experiment_text('neutron', links='salt 0.4()\nsecond 0.22', sections=sections)
    source = powder.write_project(directory, experiment=text)
    second = powder.phase_text(name='second').replace(str(powder.CELL), '6.1')
    (source / 'structures/second.edi').write_text(second)
    return source


def native_xray(directory, geometry):
    overrides = {
        '_instrument.setup_wavelength_2': 1.54439,
        '_instrument.setup_wavelength_2_to_1_ratio': 0.5,
        '_instrument.setup_polarization_coefficient': 0.5,
        '_instrument.setup_monochromator_twotheta': 26.6,
    }
    if geometry:
        overrides.update(XRAY_GEOMETRY)
    text = powder.experiment_text('xray', overrides=overrides, sections=MASK)
    return powder.write_project(directory, 'xray', experiment=text)


def native_project(directory, case):
    if case.startswith('xray'):
        return native_xray(directory, geometry=case.endswith('geometry'))
    return {
        'two-tof': native_tof,
        'segments': native_segment,
        'magnetic': native_magnetic,
        'mixed-widths': native_mixed,
    }[case](directory)


def native_run(directory, case):
    from edi import Project  # noqa: PLC0415

    project = Project.load(native_project(directory / 'native', case))
    project.export('GSAS-II', directory / 'candidate', fixed=True)
    project.export('GSAS-II', directory / 'free', fixed=False)
    project.analysis.calculate()
    profiles = []
    for exp in project.experiments:
        data = exp.data
        x = data.time_of_flight if case == 'two-tof' else data.two_theta
        profiles.append({
            'x': list(x),
            'y': list(data.intensity_calc),
            'background': list(data.intensity_bkg),
        })
    extension = Path(sys.modules[Project.__module__].__file__)
    run = {
        'profiles': profiles,
        'binding_sha256': hashlib.sha256(extension.read_bytes()).hexdigest(),
    }
    (directory / 'native.json').write_text(json.dumps(run))


def cosio_cif():
    cell = ''.join(f'_cell_length_{k} {v}\n' for k, v in zip('abc', COSIO_CELL, strict=True))
    atoms = ''.join(
        f'{label} {element} {x} {y} {z} 1 {biso / (8 * math.pi**2)} Uiso\n'
        for label, element, x, y, z, biso in COSIO_ATOMS
    )
    return f"""data_cosio
{cell}
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 90
_space_group_name_H-M_alt 'P n m a'
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
_atom_site_occupancy
_atom_site_U_iso_or_equiv
_atom_site_adp_type
{atoms}"""


def target_phases(project, case, directory, salt_cif):
    if case == 'magnetic':
        return target_magnetic(project, directory)
    cif = directory / 'salt.cif'
    cif.write_text(salt_cif)
    phases = [project.add_phase(str(cif), phasename='salt', fmthint='CIF')]
    if case == 'mixed-widths':
        cif = directory / 'second.cif'
        cif.write_text(salt_cif.replace(str(powder.CELL), '6.1'))
        phases.append(project.add_phase(str(cif), phasename='second', fmthint='CIF'))
    return phases


def target_magnetic(project, directory):
    from GSASII import GSASIIspc  # noqa: PLC0415
    from GSASII.GSASIIscriptable import SetupGeneral  # noqa: PLC0415

    cif = directory / 'cosio.cif'
    cif.write_text(cosio_cif())
    nuclear = project.add_phase(str(cif), phasename='salt', fmthint='CIF')
    magnetic = project.add_phase(str(cif), phasename='salt magnetic', fmthint='CIF')
    for row in nuclear.data['Atoms']:
        if row[1] == 'Co':
            row[1] = 'Co+2'
    moments = {'Co1': [2, 2, 2], 'Co2': [0, 2, 0]}
    magnetic.data['Atoms'] = [
        [*row[:7], *moments[row[0]], *row[7:]]
        for row in nuclear.data['Atoms']
        if row[0] in moments
    ]
    general = magnetic.data['General']
    general.update({'Type': 'magnetic', 'AtomPtrs': [3, 1, 10, 12], 'MagDmin': 1.6})
    group = general['SGData']
    group.update({'MagSpGrp': 'P n m a', 'MagPtGp': 'mmm', 'SpnFlp': [1] * 8, 'SGGray': False})
    GSASIIspc.GenMagOps(group)
    for phase in (nuclear, magnetic):
        SetupGeneral(phase.data, None)
    return [nuclear, magnetic]


def xray_parameters(settings, geometry):
    norm = (1 + math.cos(math.radians(26.6)) ** 2) / 2
    settings.pop('Lam')
    settings.update({
        'Type': 'PXC',
        'Lam1': 1.54056,
        'Lam2': 1.54439,
        'I(L2)/I(L1)': 0.5,
        'Polariz.': 0.5 / norm,
    })
    if geometry:
        settings.update({'Zero': 0.03, 'SH/L': 0.02})
    return norm


def target_bank(project, phases, mode, directory, name, settings):
    points = np.asarray(powder.observations(mode), dtype=np.float64)
    measured = directory / f'{name}.xye'
    np.savetxt(measured, points)
    parameters = {key: [value, value, 0] for key, value in settings.items()}
    bank = project.add_powder_histogram(
        str(measured), [parameters, {}], phases=phases, fmthint='Topas xye'
    )
    x, counts, sigma = points.T
    bank.data['data'][1] = [
        x,
        counts,
        1 / sigma**2,
        *[np.zeros_like(x) for _ in range(3)],
    ]
    bank.data['Limits'] = [(x[0], x[-1]), [x[0], x[-1]]]
    bank.data['Background'][0] = ['chebyschev-1', False, 1, 10.0]
    for phase in phases:
        phase.setSampleProfile(bank, 'size', 'isotropic', 1e6, LGmix=1.0)
        phase.setSampleProfile(bank, 'microstrain', 'isotropic', 0.0, LGmix=1.0)
    return bank


def target_job(directory, case):
    from GSASII.GSASIIscriptable import G2Project  # noqa: PLC0415

    from tests.fixtures.project_exports.gsas_reference import (  # noqa: PLC0415
        instrument,
        phase_cif,
    )

    project = G2Project(newgpx=str(directory / 'hand.gpx'))
    phases = target_phases(project, case, directory, phase_cif())
    mode = {'two-tof': 'tof'}.get(case, 'xray' if case.startswith('xray') else 'neutron')
    names = ('bank', 'bank2') if case in {'two-tof', 'magnetic'} else ('bank',)
    for index, name in enumerate(names, 1):
        settings = instrument(mode)
        settings['Bank'] = index if mode == 'tof' else 1
        if mode == 'neutron':
            settings.pop('Azimuth')
            settings.pop('Polariz.')
        norm = 1.0
        if mode == 'xray':
            norm = xray_parameters(settings, geometry=case.endswith('geometry'))
        elif index == 2 and mode == 'tof':
            settings['2-theta'] = 90
            settings['fltPath'] = powder.DIFC / (505.632 * math.sin(math.pi / 4))
        elif index == 2:
            settings['Lam'] = 1.9
        bank = target_bank(project, phases, mode, directory, name, settings)
        set_link_parameters(bank, phases, case, mode, norm)
        if mode == 'xray':
            points = bank.data['data'][1][0]
            bank.data['Limits'] = [(points[0], points[-1]), [11.975, 90.025], [29.975, 31.025]]
            if case.endswith('geometry'):
                bank.SampleParameters['DisplaceX'] = [0.0263429 * math.pi * 200 / 0.18, False]
    if case == 'segments':
        set_segment_background(project, bank, directory, settings)
    return project


def set_link_parameters(bank, phases, case, mode, norm):
    volume = math.prod(COSIO_CELL) if case == 'magnetic' else powder.CELL**3
    scale = powder.SCALE * volume * norm * (1 if mode == 'tof' else 100)
    bank.SampleParameters['Scale'] = [1 if case == 'mixed-widths' else scale, False]
    if case == 'mixed-widths':
        salt, second = phases
        salt.data['Histograms'][bank.name]['Scale'] = [scale, False]
        second.data['Histograms'][bank.name]['Scale'] = [0.22 * 6.1**3 * 100, False]
        size = SIZE_L + math.sqrt(SIZE_G)
        strain = STRAIN_L + math.sqrt(STRAIN_G)
        second.setSampleProfile(
            bank,
            'size',
            'isotropic',
            1.8 * 2.4 / (100 * math.pi * size),
            LGmix=SIZE_L / size,
        )
        second.setSampleProfile(
            bank,
            'microstrain',
            'isotropic',
            100 * math.pi * strain / 0.018,
            LGmix=STRAIN_L / strain,
        )


def set_segment_background(project, bank, directory, settings):
    background = target_bank(project, [], 'neutron', directory, 'fixed-background', settings)
    x = background.data['data'][1][0]
    knots, heights = np.asarray(SEGMENTS).T
    background.data['data'][1][1] = np.interp(x, knots, heights)
    background.data['Background'][0][-1] = 0
    bank.data['Background'][0][-1] = 0
    bank.set_background('fixedHist', background)
    bank.set_background('fixedFileMult', 1.0)


def measured_banks(project):
    background_names = {
        h.data['Background'][1]['background PWDR'][0] for h in project.histograms()
    }
    return [h for h in project.histograms() if h.name not in background_names]


def same_numbers(actual, expected, requirement, *, atol=1e-12):
    np.testing.assert_allclose(actual, expected, rtol=1e-6, atol=atol, err_msg=requirement)


def compare_bank(actual, expected, actual_project, expected_project):
    """Check fields from S4-S23 through the pinned target reader."""
    np.testing.assert_array_equal(
        actual.data['data'][1][:2],
        expected.data['data'][1][:2],
        err_msg='Every measured point and count is preserved',
    )
    same_numbers(actual.data['data'][1][2], expected.data['data'][1][2], 'Inverse variances')
    same_numbers(
        actual.data['Limits'], expected.data['Limits'], 'Fitted range and excluded points'
    )
    ai, ei = [bank.data['Instrument Parameters'][0] for bank in (actual, expected)]
    for key in ei.keys() - {'Bank'}:
        if isinstance(ei[key][1], str):
            if ai[key][1] != ei[key][1]:
                raise ValueError(f'Unexpected beam type {ai[key][1]} vs {ei[key][1]}')
        else:
            same_numbers(ai[key][1], ei[key][1], 'Instrument ' + key)
        if ai[key][2]:
            raise ValueError(f'The fixed export leaves {key} adjustable')
    same_numbers(ai['Bank'][1], ei['Bank'][1], 'Bank number')
    for key in ('Scale', 'DisplaceX', 'DisplaceY'):
        same_numbers(actual.SampleParameters[key], expected.SampleParameters[key], 'Sample ' + key)
    actual_back, expected_back = [
        bank.data['Background'][1]['background PWDR'][0] for bank in (actual, expected)
    ]
    if expected_back:
        ahist = actual_project.histogram(actual_back)
        ehist = expected_project.histogram(expected_back)
        same_numbers(ahist.data['data'][1][:2], ehist.data['data'][1][:2], 'Fixed background grid')
        if actual.data['Background'][1]['background PWDR'][1:] != [1, False]:
            raise ValueError('The fixed background contribution must have multiplier one held')
    elif actual_back:
        raise ValueError('A series background unexpectedly references another histogram')
    same_numbers(
        actual.data['Background'][0][1:], expected.data['Background'][0][1:], 'Series background'
    )
    return {
        'points': len(expected.data['data'][1][0]),
        'bank_angle': ei.get('2-theta', [None, None])[1],
        'calibration': {k: ei[k][1] for k in ('difC', 'difA', 'Zero') if k in ei},
        'fixed_background': bool(expected_back),
    }


def phase_role(phase):
    return 'magnetic' if phase.data['General']['Type'] == 'magnetic' else phase.name


def compare_phase(actual, expected, pairs):
    from GSASII.GSASIIspc import AllOps  # noqa: PLC0415

    attrs = [phase.data['General'] for phase in (actual, expected)]
    symmetry = [set(AllOps(general['SGData'])[0]) for general in attrs]
    if symmetry[0] != symmetry[1]:
        raise ValueError('The complete space-group operator sets differ')
    same_numbers(attrs[0]['Cell'][1:8], attrs[1]['Cell'][1:8], 'Cell lengths, angles and volume')
    if attrs[0]['Type'] != attrs[1]['Type']:
        raise ValueError('Nuclear and magnetic phase roles differ')
    if attrs[0]['Type'] == 'magnetic':
        same_numbers(attrs[0]['MagDmin'], attrs[1]['MagDmin'], 'Magnetic d minimum')
        same_numbers(
            attrs[0]['SGData']['SpnFlp'], attrs[1]['SGData']['SpnFlp'], 'Magnetic operator signs'
        )
    asites, esites = [
        {atom[0]: atom for atom in phase.data['Atoms']} for phase in (actual, expected)
    ]
    if asites.keys() != esites.keys():
        raise ValueError('The phase site labels differ from the authored CIF')
    for site, a in asites.items():
        e = esites[site]
        acx, act, _, acia = attrs[0]['AtomPtrs']
        ecx, ect, _, ecia = attrs[1]['AtomPtrs']
        if a[act] != e[ect]:
            raise ValueError(f'Site {site} changes its scattering species')
        width = 7 if attrs[0]['Type'] == 'magnetic' else 4
        same_numbers(a[acx : acx + width], e[ecx : ecx + width], f'Site {site} values', atol=1e-5)
        same_numbers(a[acia + 1], e[ecia + 1], f'Site {site} Uiso', atol=1e-5)
        if a[2]:
            raise ValueError(f'The fixed export leaves site {site} adjustable')
    for abank, ebank in pairs:
        ah, eh = [p.data['Histograms'][h.name] for p, h in ((actual, abank), (expected, ebank))]
        same_numbers(ah['Scale'], eh['Scale'], 'Phase scale and flag')
        for field in ('Size', 'Mustrain'):
            same_numbers(ah[field][1][::2], eh[field][1][::2], 'Sample ' + field)
            if any(ah[field][2]):
                raise ValueError(f'The fixed export leaves {field} adjustable')


def check_free_directions(project, case):
    records = project.data['Constraints']['data']
    if case == 'two-tof':
        banks = measured_banks(project)
        if not any(bank.data['Instrument Parameters'][0]['sig-1'][2] for bank in banks):
            raise ValueError('The linked TOF gaussian coefficient has no free driver')
        expected = {'sig-1': {banks[0].ranId: 1.0, banks[1].ranId: 1.0}}
        seen = {
            row[0][1].name: {var.histogram: multiplier for multiplier, var in row[:2]}
            for row in records['Hist']
            if len(row) == 5 and row[-1] == 'e'
        }
        if seen != expected:
            raise ValueError('The two TOF banks must share their independently specified width')
        return ['linked sigma-1']
    if case == 'segments':
        salt = project.phase('salt')
        sodium, chloride = salt.data['Atoms']
        if 'U' not in sodium[2]:
            raise ValueError('The sodium displacement driver must remain free')
        # GSAS-II sets the dependent value to (first multiplier / second) times the driver.
        wanted = [(0.9 / 1.1, sodium[-1]), (1.0, chloride[-1])]
        for row in records['Phase']:
            if (
                len(row) == 5
                and row[-1] == 'e'
                and all(var.name == 'AUiso' and var.phase == salt.ranId for _, var in row[:2])
                and [(mult, var.atom) for mult, var in row[:2]] == wanted
            ):
                return ['chloride Uiso = 0.9 / 1.1 * sodium Uiso']
        raise ValueError('The sodium/chloride Uiso equivalence is missing or changes direction')
    return []


def fitted(x, limits):
    low, high = limits[1]
    result = (x >= low) & (x <= high)
    for low, high in limits[2:]:
        result &= (x < low) | (x > high)
    return result


def calculate(project):
    project.data['Controls']['data']['max cyc'] = 0
    project.do_refinements([{}])


def digest(values):
    return hashlib.sha256(np.asarray(values, dtype='<f8').tobytes()).hexdigest()


def compare_profiles(actual, reference, native, *, geometry):
    x = np.asarray(reference.getdata('x'))
    mask = fitted(x, reference.data['Limits'])
    np.testing.assert_array_equal(
        x, native['x'], err_msg='Both engines use the same measured axis'
    )
    hand = np.asarray(reference.getdata('ycalc'))[mask]
    hand_bkg = np.asarray(reference.getdata('background'))[mask]
    emitted = np.asarray(actual.getdata('ycalc'))[mask]
    native_y = np.asarray(native['y'])[mask]
    native_bkg = np.asarray(native['background'])[mask]
    if not np.all(np.isfinite([hand, hand_bkg, emitted, native_y, native_bkg])):
        raise ValueError('A fitted point is missing a finite calculation')
    peak = float(np.max(hand))
    hand_area = float(np.sum(hand - hand_bkg))
    if peak <= 0 or hand_area <= 0:
        raise ValueError('The hand job must produce positive signal')
    same_job = float(np.max(np.abs(emitted - hand)) / peak)
    rms = float(np.sqrt(np.mean((native_y - hand) ** 2)) / peak)
    native_area = float(np.sum(native_y - native_bkg))
    area = abs(native_area - hand_area) / hand_area
    return {
        'fitted_points': int(np.count_nonzero(mask)),
        'x_sha256': digest(x),
        'fitted_x_sha256': digest(x[mask]),
        'hand_ycalc_sha256': digest(hand),
        'hand_background_sha256': digest(hand_bkg),
        'emitted_ycalc_sha256': digest(emitted),
        'native_ycalc_sha256': digest(native_y),
        'native_background_sha256': digest(native_bkg),
        'hand_peak': peak,
        'hand_net_area_bins': hand_area,
        'native_net_area_bins': native_area,
        'same_job_max_over_peak': same_job,
        'native_rms_over_peak': rms,
        'native_net_area_relative_error': area,
        'same_job_pass': same_job <= SAME_JOB_LIMIT,
        'conversion_gated': not geometry,
        'conversion_pass': None
        if geometry
        else rms <= CONVERSION_LIMIT and area <= CONVERSION_LIMIT,
    }


def run_case(root, case, edi_python):
    from GSASII.GSASIIscriptable import G2Project  # noqa: PLC0415

    directory = root / case
    directory.mkdir()
    target = target_job(directory, case)
    subprocess.run(
        [edi_python, '-m', __spec__.name, 'native', str(directory), case],
        check=True,
        env={**os.environ, 'PYTHONPATH': f'{Path.cwd() / "lib"}:{Path.cwd()}'},
        timeout=20,
    )
    emitted = directory / 'candidate/project.gpx'
    input_hash = hashlib.sha256(emitted.read_bytes()).hexdigest()
    free = G2Project(gpxfile=str(directory / 'free/project.gpx'))
    free_directions = check_free_directions(free, case)
    check = G2Project(gpxfile=str(emitted))
    abanks, ebanks = [measured_banks(proj) for proj in (check, target)]
    pairs = list(zip(abanks, ebanks, strict=True))
    aphase, ephase = [{phase_role(p): p for p in proj.phases()} for proj in (check, target)]
    if aphase.keys() != ephase.keys():
        raise ValueError('The emitted project does not have the hand job phase roles')
    fields = [compare_bank(a, e, check, target) for a, e in pairs]
    for phase in ephase:
        compare_phase(aphase[phase], ephase[phase], pairs)
    calculate(target)
    calculate(check)
    native = json.loads((directory / 'native.json').read_text(encoding='utf-8'))
    for (a, e), evidence, model in zip(pairs, fields, native['profiles'], strict=True):
        evidence.update(compare_profiles(a, e, model, geometry=case.endswith('geometry')))
    return {
        'case': case,
        'phase_roles': sorted(ephase),
        'field_comparison_pass': True,
        'edi_binding_sha256': native['binding_sha256'],
        'free_directions': free_directions,
        'emitted_input_sha256': input_hash,
        'export_notes_sha256': hashlib.sha256(
            (directory / 'candidate/export_notes.txt').read_bytes()
        ).hexdigest(),
        'hand_sha256': hashlib.sha256((directory / 'hand.gpx').read_bytes()).hexdigest(),
        'banks': fields,
    }


def main():
    if len(sys.argv) > 1 and sys.argv[1] == 'native':
        native_run(Path(sys.argv[2]), sys.argv[3])
        return
    from GSASII.GSASIIscriptable import G2ImportException  # noqa: PLC0415

    from tests.fixtures.project_exports.gsas_reference import REVISION  # noqa: PLC0415

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('edi_python', type=Path)
    parser.add_argument('work', type=Path)
    parser.add_argument('edi_commit')
    parser.add_argument('crysta_commit')
    parser.add_argument('--cases', choices=CASES, nargs='+', default=CASES)
    args = parser.parse_args()
    args.work.mkdir()
    lock = Path('tools/deps/gsas-ii/pixi.lock')
    receipt = {
        'edi': args.edi_commit,
        'crysta': args.crysta_commit,
        'gsas_ii': REVISION,
        'lock_sha256': hashlib.sha256(lock.read_bytes()).hexdigest(),
        'driver_sha256': hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        'same_job_limit': SAME_JOB_LIMIT,
        'conversion_limit': CONVERSION_LIMIT,
        'cycles': 0,
        'cases': [],
        'errors': {},
    }
    for case in args.cases:
        try:
            row = run_case(args.work.resolve(), case, args.edi_python.resolve())
            receipt['cases'].append(row)
        except (
            ValueError,
            AssertionError,
            RuntimeError,
            TypeError,
            KeyError,
            G2ImportException,
            subprocess.SubprocessError,
        ) as error:
            print(f'{case}: {error}', file=sys.stderr)
            receipt['errors'][case] = str(error)
    path = args.work / 'receipt.json'
    path.write_text(json.dumps(receipt, indent=2, allow_nan=False) + '\n')
    if receipt['errors'] or any(
        not bank['same_job_pass'] or bank['conversion_pass'] is False
        for row in receipt['cases']
        for bank in row['banks']
    ):
        raise SystemExit(f'Failed GSAS-II checks recorded in {path}')


if __name__ == '__main__':
    main()
