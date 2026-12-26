# SPDX-License-Identifier: BSD-3-Clause
"""Build the CLI projects of the ceria size-strain round robin, Le Mans laboratory X-ray.

The round robin (D. Balzar et al., J. Appl. Cryst. 37, 911 (2004)) measured two CeO2 powders on
the same instruments: an annealed one with narrow lines, used as the instrumental standard, and a
nanocrystalline one with broadened lines. Le Mans recorded both with Cu K-alpha 1 and 2 and a
graphite monochromator in the diffracted beam, 20 to 150 degrees in steps of 0.01 degree.

``pd-xray-cwl_ceo2-round-robin`` holds both, each fitted on its own. The standard has its cell
fixed at an assumed reference value and the instrument's terms free (zero, sample displacement, U,
V, W, X, Y and the FCJ asymmetry, D/L tied to S/L) with its background. Its intensities are
extracted (Le Bail), so the atoms' model does not limit the fit. The sample has ``lemans.irf``,
the standard's fitted instrument, loaded and fixed, and only its own terms free. Both start a
little off their fits, so the patterns open close to the data and Fit has work to do. The standard
then needs the intensities of its fit, which the builder writes into its experiment: without them
it would be drawn from the atoms at a scale that means nothing.
``pd-xray-cwl_ceo2-round-robin_sample`` is a test project: the same sample alone. The builder also
writes ``lemans.irf`` to both ``data`` folders. The example's is published with its entries, the
file a user is given to fit the sample without the standard.

The patterns are the round robin's ``.xy`` files, checked by their SHA-256; each uncertainty is the
square root of the count.

Usage (writes both projects under ``docs/user/cli/``; neither directory may exist)::

    pixi run python tools/cli_projects/build_ceo2_round_robin.py ROUND_ROBIN_DIR
"""

from __future__ import annotations

import hashlib
import math
import re
import shutil
import sys
import tempfile
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[2]
CASE_ID = 'pd-xray-cwl_ceo2-round-robin'
SAMPLE_ID = 'pd-xray-cwl_ceo2-round-robin_sample'
FILES = {
    'lebailsh.xy': '68f40c766077489fc57f0a4de8f3e1ea689645bc8179ccbed8f56878e9722f5b',
    'lebailbr.xy': '60f6d32786d79b27600699619b2f98e80596a679bcdfab1bdf6c399d71b4b3e3',
}
CHEBYSHEV_TERMS = 6
# The round robin's annealed ceria has no certified cell (the paper gives a = 5.41 A). The lesson
# borrows the certified value of another ceria, NIST SRM 674b (5.41153(30) A, certificate Table 3),
# as an assumed reference: fixed, so the zero and the displacement carry the angle calibration.
REFERENCE_A = 5.41153
# Where the example's fits start: peaks too narrow, and shifted by a fifth of their width.
STANDARD_START = {
    'broad_gauss_u': 0.001,
    'broad_gauss_v': -0.001,
    'broad_gauss_w': 0.001,
    'broad_lorentz_x': 0.01,
    'broad_lorentz_y': 0.01,
}
STANDARD_SHIFT = (-0.03, 0.03)  # the zero and the sample displacement, degrees
STANDARD_BACKGROUND = 90.0
SAMPLE_SCALE = 0.007
SAMPLE_ZERO = 0.05
SAMPLE_ROUGHNESS = (0.1, 0.05)


def read_pattern(path: Path) -> edi.PdCwlData:
    """The round robin's ``.xy``: two header lines, then 2-theta and counts."""
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    if digest != FILES[path.name]:
        raise SystemExit(f'refusing: {path} has SHA-256 {digest}, not the round robin file')
    lines = path.read_text(encoding='latin-1').splitlines()[2:]
    rows = [line.split() for line in lines if line.strip()]
    two_theta = [float(row[0]) for row in rows]
    counts = [float(row[1]) for row in rows]
    return edi.PdCwlData(
        two_theta=two_theta,
        intensity_meas=counts,
        intensity_meas_su=[math.sqrt(max(count, 1.0)) for count in counts],
    )


def structure(name: str, length_a: float) -> edi.Structure:
    # Fm-3m, Ce on 4a and O on 8c (the round robin's page). The displacements are free
    # only for the sample.
    return edi.StructureFactory.from_dict({
        'name': name,
        'space_group': {'name_h_m': 'F m -3 m'},
        'cell': {'length_a': length_a},
        'atom_sites': [
            {
                'id': 'Ce',
                'type_symbol': 'Ce',
                'wyckoff_letter': 'a',
                'fract': (0.0, 0.0, 0.0),
                'occupancy': 1.0,
                'adp_iso': 0.3,
            },
            {
                'id': 'O',
                'type_symbol': 'O',
                'wyckoff_letter': 'c',
                'fract': (0.25, 0.25, 0.25),
                'occupancy': 1.0,
                'adp_iso': 0.6,
            },
        ],
    })


def experiment(name: str, structure_id: str, *, standard: bool) -> edi.ExperimentBase:
    """A Le Mans experiment with its background free.

    The standard's also has its instrument terms free: the widths, the FCJ asymmetry, the zero and
    the sample displacement; its scale is fixed, since a Le Bail fit extracts the intensities.
    The sample's resolution comes from the instrument file instead, and it has no displacement, as
    an experiment created in the app has none.
    """
    shape = (
        '_peak_profile.function cwl_tch_pseudo_voigt_fcj\n'
        '_instrument_profile.asym_fcj_sl 0.02()\n_instrument_profile.asym_fcj_dl 0.02'
        if standard
        else '_peak_profile.function cwl_tch_pseudo_voigt'
    )
    shift = '\n_instrument.calib_sample_displacement 0.0()' if standard else ''
    scale = '1.0' if standard else '1.0()'
    microstructure = (
        ''
        if standard
        else 'loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
        f'{structure_id} isotropic\n'
    )
    terms = '\n'.join(
        f'{order + 1} {order} {100.0 if order == 0 else 0.0}()' for order in range(CHEBYSHEV_TERMS)
    )
    return edi.ExperimentFactory.from_cif_str(f"""data_{name}
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.radiation_probe xray
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "constant wavelength"
{shape}
_peak_profile.cutoff_widths 30.0
_instrument_profile.broad_gauss_u 0.004()
_instrument_profile.broad_gauss_v -0.002()
_instrument_profile.broad_gauss_w 0.002()
_instrument_profile.broad_lorentz_x 0.01()
_instrument_profile.broad_lorentz_y 0.02()
_instrument.calib_twotheta_offset 0.0(){shift}
_instrument.setup_wavelength 1.540560
_instrument.setup_wavelength_2 1.544400
_instrument.setup_wavelength_2_to_1_ratio 0.5
_instrument.setup_polarization_coefficient 0.5
_instrument.setup_monochromator_twotheta 26.57
_background.type chebyshev
_background.x_min 20.0
_background.x_max 150.0
loop_
_background.id
_background.order
_background.coef
{terms}
loop_
_linked_structure.structure_id
_linked_structure.scale
{structure_id} {scale}
{microstructure}""")


def project(name: str, title: str, description: str = '') -> edi.Project:
    built = edi.Project()
    built.metadata.name = name
    built.metadata.title = title
    if description:
        built.metadata.description = description
    # CIF's empty value until the examples credit their authors, as every catalogue project has it.
    built.metadata.authors = '.'
    # A new project holds one unnamed structure and experiment; the builder adds its own.
    built.structures.clear()
    built.experiments.clear()
    return built


def build_standard(data: edi.PdCwlData) -> edi.Project:
    """The standard alone, its cell fixed, the instrument's terms free."""
    standard = project(
        CASE_ID,
        'CeO₂ [Fm-3m] · Standard and sample, laboratory X-ray',
        'Instrument from a standard · Size and surface roughness of a sample',
    )
    annealed = structure('annealed', REFERENCE_A)
    annealed.calc_method = 'le_bail'
    standard.structures.add(annealed)
    fitted = experiment('standard', 'annealed', standard=True)
    fitted.data = data
    standard.experiments.add(fitted)
    # The FCJ profile has S/L and D/L alike, so a fit of both tells them apart by nothing.
    profile = standard.experiments['standard'].instrument_profile
    standard.analysis.aliases.create(id='asym_sl', param=profile.asym_fcj_sl)
    standard.analysis.aliases.create(id='asym_dl', param=profile.asym_fcj_dl)
    standard.analysis.constraints.create(id='1', expression='asym_dl = asym_sl')
    return standard


def start_calibration(standard: edi.Project, first: edi.Project) -> None:
    """Start the standard from the tutorial's first stage, its background and angle calibration.

    A Le Bail fit's end depends on its start, so this gives the one-fit example and the tutorial's
    two stages the same result.
    """
    fitted = first.experiments['standard']
    for parameter in first.free_parameters:
        parameter.free = False
    stage = _first_stage(fitted)
    for parameter in stage:
        parameter.free = True
    first.analysis.fit()
    for target, source in zip(_first_stage(standard.experiments['standard']), stage, strict=True):
        target.value = source.value


def _first_stage(fitted: edi.ExperimentBase) -> list[edi.Parameter]:
    return [
        fitted.instrument.calib_twotheta_offset,
        fitted.instrument.calib_sample_displacement,
        *[term.coef for term in fitted.background_terms],
    ]


def start_standard(standard: edi.Project) -> None:
    """Set the example's start of the standard."""
    fitted = standard.experiments['standard']
    for name, value in STANDARD_START.items():
        getattr(fitted.instrument_profile, name).value = value
    fitted.instrument.calib_twotheta_offset.value = STANDARD_SHIFT[0]
    fitted.instrument.calib_sample_displacement.value = STANDARD_SHIFT[1]
    for term in fitted.background_terms:
        term.coef.value = STANDARD_BACKGROUND if term.order == 0 else 0.0


def start_sample(example: edi.Project) -> None:
    """Set the example's start of the sample; the rest starts as in the test project."""
    fitted = example.experiments['sample']
    fitted.linked_structures['broadened'].scale.value = SAMPLE_SCALE
    fitted.instrument.calib_twotheta_offset.value = SAMPLE_ZERO
    fitted.surface_roughness.pitschke_a.value = SAMPLE_ROUGHNESS[0]
    fitted.surface_roughness.pitschke_b.value = SAMPLE_ROUGHNESS[1]


def copy_intensities(fitted: Path, start: Path) -> None:
    """Copy the extracted intensities of a fitted experiment file into the example's."""
    loop = re.search(r'loop_\n_extracted_intensity\..*?\n\n', fitted.read_text('utf-8'), re.DOTALL)
    text = start.read_text(encoding='utf-8')
    place = '_absorption.type none\n'
    if loop is None or text.count(place) != 1:
        raise SystemExit(f'refusing: {fitted} has no intensities, or {start} no place for them')
    start.write_text(text.replace(place, loop[0] + place), encoding='utf-8')


def build_sample(irf: Path, data: edi.PdCwlData) -> edi.Project:
    """The sample alone, a test project."""
    sample = project(
        SAMPLE_ID,
        'CeO₂ [Fm-3m] · Nanocrystalline, size and strain, laboratory X-ray',
        'Size-strain round robin · the sample',
    )
    add_sample(sample, irf, data)
    return sample


def add_sample(target: edi.Project, irf: Path, data: edi.PdCwlData) -> None:
    """Add the sample with the instrument file, only its own terms free."""
    target.structures.add(structure('broadened', 5.41))
    fitted = experiment('sample', 'broadened', standard=False)
    fitted.load_instrument_file(str(irf))
    fitted.data = data
    target.experiments.add(fitted)
    free_sample_terms(target)


def free_sample_terms(sample: edi.Project) -> None:
    """The sample's own terms: size, displacements, roughness, cell, scale, zero and background.

    Without a surface roughness the displacements take up the loss at low angles and go negative.

    The strain stays the standard's, part of the instrument, as in the round robin's model: freed
    on these data, a strain term goes negative.
    """
    fitted = sample.experiments['sample']
    size = fitted.microstructure['broadened']
    size.size_model = 'isotropic'
    size.size_lorentz = 0.1
    size.size_gauss = 0.03
    fitted.surface_roughness_type = 'pitschke'
    broadened = sample.structures['broadened']
    for parameter in (
        broadened.atom_sites['Ce'].adp_iso,
        broadened.atom_sites['O'].adp_iso,
        fitted.surface_roughness.pitschke_a,
        fitted.surface_roughness.pitschke_b,
        size.size_lorentz,
        size.size_gauss,
        fitted.linked_structures['broadened'].scale,
        fitted.instrument.calib_twotheta_offset,
        broadened.cell.length_a,
        *[term.coef for term in fitted.background_terms],
    ):
        parameter.free = True


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    source = Path(argv[1])
    cli = ROOT / 'docs' / 'user' / 'cli'
    targets = {key: cli / key / 'project' for key in (CASE_ID, SAMPLE_ID)}
    for target in targets.values():
        if target.exists():
            print(f'refusing: {target} exists; remove it to rebuild', file=sys.stderr)
            return 1
    standard_data = read_pattern(source / 'lebailsh.xy')
    sample_data = read_pattern(source / 'lebailbr.xy')

    standard = build_standard(standard_data)
    start_calibration(standard, build_standard(standard_data))
    # The reference fit of the standard, on a copy so the example keeps its start, and the
    # instrument file it exports.
    irf = cli / CASE_ID / 'data' / 'lemans.irf'
    with tempfile.TemporaryDirectory() as folder:
        copy = Path(folder) / CASE_ID
        standard.save_as(str(copy))
        calibration = edi.Project.load(str(copy))
        calibration.analysis.fit()
        calibration.experiments['standard'].save_instrument_file(str(irf))
        calibration.save()

        # Each experiment is fitted alone: the standard by Le Bail, the sample by Rietveld.
        example = build_standard(standard_data)
        start_standard(example)
        add_sample(example, irf, sample_data)
        start_sample(example)
        example.analysis.fitting_mode = 'independent'
        example.save_as(str(targets[CASE_ID]))
        experiment_file = Path('experiments') / 'standard.edi'
        copy_intensities(copy / experiment_file, targets[CASE_ID] / experiment_file)
    shutil.copyfile(irf, cli / SAMPLE_ID / 'data' / 'lemans.irf')
    build_sample(irf, sample_data).save_as(str(targets[SAMPLE_ID]))
    return 0


if __name__ == '__main__':
    raise SystemExit(main(sys.argv))
