"""Neutron powder projects with a known truth, for the groups of Auto fit.

The time-of-flight project is described in pulsed.py; the others are at constant wavelength.

Two iron atoms at 0 0 z and 0 0 -z in P 4/m m m, so that a project has a cell of two lengths, one
coordinate and one displacement. A second phase, where a pattern has one, is iron at 0 0 0 in
P m -3 m. Truth, best fit and uncertainties come from the textbook formulas
in tests/fixtures/auto_fit_rule/patterns.py and from:

- preferred orientation: W. A. Dollase, J. Appl. Cryst. 19, 267 (1986);
- surface roughness: P. Suortti, J. Appl. Cryst. 5, 325 (1972), equal to 1 at 180 degrees;
- X-ray form factor of iron: International Tables for Crystallography C, table 6.1.1.4.
"""

import math
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from tests.fixtures.auto_fit_groups import pulsed
from tests.fixtures.auto_fit_negative import projects as negative
from tests.fixtures.auto_fit_negative.projects import IRON, IRON_CONSTANT
from tests.fixtures.auto_fit_rule import patterns

ROOT = Path(__file__).parents[3]
# Every reflection there is at this wavelength. None lies within 1.5 percent of this limit, which
# a small change of the cell could take a reflection across, and none within two degrees above the
# last point, where the engine leaves the tail of a peak out.
D_MIN = patterns.WAVELENGTH / 2
ANGLES = np.round(np.arange(15, 118.01, 0.1), 4)
ONE_PEAK = np.round(np.arange(34, 39.01, 0.05), 4)
MIDDLE = 60.0
TRUTH = {
    'scale': 30.0,
    'a': 2.95,
    'c': 4.18,
    'z': 0.12,
    'adp_iso': 0.4,
    'zero': 0.03,
    'level': 20.0,
    'slope': 6.0,
    'u': 0.12,
    'v': -0.08,
    'w': 0.06,
    'x': 0.05,
    'y': 0.04,
    'r': 1.0,
    'other': 0.0,
    'other_a': 3.55,
    'rough_a': 0.0,
    'rough_b': 0.0,
}
OTHER_B = 0.4
PROFILE = 'experiment.instrument_profile.'
# The path of each term in a report.
PATHS = {
    'scale': 'experiment.linked_structures[fe].scale',
    'a': 'structure.cell.length_a',
    'c': 'structure.cell.length_c',
    'z': 'structure.atom_sites[Fe].fract_z',
    'adp_iso': 'structure.atom_sites[Fe].adp_iso',
    'zero': 'experiment.instrument.calib_twotheta_offset',
    'level': 'experiment.background[1].coef',
    'slope': 'experiment.background[2].coef',
    'u': PROFILE + 'broad_gauss_u',
    'v': PROFILE + 'broad_gauss_v',
    'w': PROFILE + 'broad_gauss_w',
    'x': PROFILE + 'broad_lorentz_x',
    'y': PROFILE + 'broad_lorentz_y',
}
TERMS = tuple(PATHS)
# In place of B, where a pattern has a displacement along each axis.
TENSOR = {
    'b11': 'structure.atom_site_aniso[Fe].adp_11',
    'b33': 'structure.atom_site_aniso[Fe].adp_33',
}
WIDTHS = ('u', 'v', 'w', 'x', 'y')


def _families(a, c):
    """Return the angle independent parts of each reflection family: indices, d and count."""
    found = {}
    across, along = int(a / D_MIN) + 1, int(c / D_MIN) + 1
    for h in range(-across, across + 1):
        for k in range(-across, across + 1):
            for index in range(-along, along + 1):
                key = (h * h + k * k, index * index)
                if key == (0, 0):
                    continue
                d = 1 / math.sqrt(key[0] / a**2 + key[1] / c**2)
                if d >= D_MIN:
                    found[key] = (d, found.get(key, (0, 0))[1] + 1)
    return sorted(found.items())


def _oriented(square_cosine, r):
    """Return Dollase's factor for the angle between a reflection and the axis 0 0 1."""
    return (r * r * square_cosine + (1 - square_cosine) / r) ** -1.5


def _xray(d, rough_a, rough_b):
    """Return what a flat plate with a rough surface makes of iron's nuclear intensity."""
    sine = patterns.WAVELENGTH / (2 * d)
    factor = IRON_CONSTANT + sum(a * math.exp(-b / (4 * d * d)) for a, b in IRON)
    polarised = (1 + math.cos(2 * math.asin(sine)) ** 2) / 2
    left = rough_a + (1 - rough_a) * math.exp(-rough_b / sine)
    full = rough_a + (1 - rough_a) * math.exp(-rough_b)
    return (factor / (patterns.LENGTH / 10)) ** 2 * polarised * left / full


def calculate(angles, *, xray=False, **v):
    """Return the pattern at the measured angles for the values named in TRUTH."""
    peaks = []
    for (_, along), (d, count) in _families(v['a'], v['c']):
        wave = math.cos(2 * math.pi * math.sqrt(along) * v['z']) ** 2
        square_cosine = along * d**2 / v['c'] ** 2
        displaced = v['adp_iso']
        if 'b33' in v:
            displaced = v['b33'] * square_cosine + v['b11'] * (1 - square_cosine)
        turned = _oriented(square_cosine, v['r'])
        strength = count * patterns.intensity(d, displaced) * wave * turned
        if xray:
            strength *= _xray(d, v['rough_a'], v['rough_b'])
        peaks.append((d, strength))
    for _, (d, count) in _families(v['other_a'], v['other_a']) if v['other'] else ():
        # One atom in the cell where the first phase has two, on the scale of that phase.
        strength = count * patterns.intensity(d, OTHER_B) / 4
        peaks.append((d, strength * v['other'] / v['scale']))
    pattern = patterns.constant_wavelength(
        angles - v['zero'],
        peaks,
        scale=v['scale'],
        gauss=(v['u'], v['v'], v['w']),
        lorentz=(v['x'], v['y']),
    )
    return pattern + v['level'] + v['slope'] * (angles / MIDDLE - 1)


@dataclass(frozen=True)
class Case:
    """One pattern: what is true and what the project starts from."""

    truth: dict = field(default_factory=dict)
    start: dict = field(default_factory=dict)
    angles: np.ndarray = field(default_factory=lambda: ANGLES, repr=False, compare=False)
    xray: bool = False
    # Whether the project has preferred orientation and absorption at values that change nothing.
    neutral: bool = False

    @property
    def terms(self):
        """Return the terms of the model, without any effect."""
        own = [name for name in TERMS if name != 'adp_iso'] if 'b33' in self.truth else TERMS
        return (*own, *(name for name in TENSOR if name in self.truth))

    @property
    def true(self):
        return TRUTH | self.truth

    @property
    def begin(self):
        unknown = {'r': 1.0, 'rough_a': 0.0, 'rough_b': 0.0, 'zero': 0.0}
        return self.true | unknown | self.start

    def observations(self):
        """Return the pattern of the truth, each point off by one sigma, up and down in turn."""
        pure = calculate(self.angles, xray=self.xray, **self.true)
        sigma = np.sqrt(pure)
        return pure + sigma * np.where(np.arange(len(pure)) % 2, -1.0, 1.0), sigma

    def reflections(self):
        """Return how many reflection families lie at the measured angles."""
        found = _families(self.true['a'], self.true['c'])
        places = [
            2 * math.degrees(math.asin(patterns.WAVELENGTH / (2 * d))) for _, (d, _) in found
        ]
        return sum(self.angles[0] <= place <= self.angles[-1] for place in places)

    def sum_at(self, **values):
        observed, sigma = self.observations()
        left = (observed - calculate(self.angles, xray=self.xray, **self.begin | values)) / sigma
        return float(left @ left)

    def best(self, free=None, **held):
        """Fit the free terms, the others as the project starts or as given in `held`.

        Return the values, their uncertainties and the sum of squares.
        """
        free = [name for name in free or self.terms if name not in held]
        fixed = {k: v for k, v in self.begin.items() if k not in free} | held

        def model(**values):
            return calculate(self.angles, xray=self.xray, **fixed | values)

        return patterns.least_squares(
            model, {name: self.true[name] for name in free}, *self.observations()
        )


def _cell(part):
    return {'a': TRUTH['a'] * (1 + part), 'c': TRUTH['c'] * (1 - part)}


def _widths(factor):
    """Return Gaussian and Lorentzian terms for peaks `factor` times as wide."""
    gauss = {name: TRUTH[name] * factor**2 for name in 'uvw'}
    return gauss | {name: TRUTH[name] * factor for name in 'xy'}


NEAR = {'scale': 28.0, 'adp_iso': 0.5, 'z': 0.121, 'level': 22.0, 'slope': 0.0}
XRAY = {'scale': 0.3, 'adp_iso': 0.3}
XRAY_START = {'scale': 0.28, 'adp_iso': 0.4}
CASES = {
    # The start is close: the calculated intensities are those of the pattern already.
    'near': Case(start=NEAR),
    # The atoms are far from their places, so the calculated intensities are wrong.
    'far': Case(start=NEAR | {'z': 0.17}),
    # One peak cannot give two cell lengths and an offset, or three Gaussian widths.
    'one-peak': Case(start=NEAR, angles=ONE_PEAK),
    # Poor starts.
    'cell-0.05': Case(start=NEAR | _cell(0.0005)),
    'cell-0.1': Case(start=NEAR | _cell(0.001)),
    'cell-0.2': Case(start=NEAR | _cell(0.002)),
    'narrow': Case(start=NEAR | _widths(0.6)),
    'wide': Case(start=NEAR | _widths(1.6)),
    'all-poor': Case(start=NEAR | _cell(0.001) | _widths(1.6)),
    # Peaks far too wide on a cell that is right: the profile cannot be fitted at once.
    'far-broad': Case(start=NEAR | {'z': 0.17} | _widths(8)),
    # The atoms on a place that turns strong reflections into weak ones, and the same with peaks
    # far too wide: nothing of the profile can be fitted with these intensities.
    'wrong-atoms': Case(start=NEAR | {'z': 0.25}),
    'wrong': Case(start=NEAR | {'z': 0.25} | _widths(8)),
    'broad': Case(start=NEAR | _cell(0.022) | _widths(20)),
    'again': Case(start=NEAR | {'z': 0.33} | _cell(0.05) | _widths(8)),
    'again-in-vain': Case(start=NEAR | {'z': 0.25} | _cell(0.05)),
    # Two ends far from the best fit, and the lower one is not physical.
    'lower-refused': Case(start=NEAR | {'z': 0.17} | _cell(0.05) | _widths(3)),
    'wrong-narrow': Case(start=NEAR | {'z': 0.25} | _cell(-0.022) | _widths(0.4)),
    'wrong-broad': Case(start=NEAR | {'z': 0.25} | _cell(0.05) | _widths(3)),
    # Ticked at once from here, one fit ends in a wrong minimum.
    'far-wrong': Case(start=NEAR | {'z': 0.17} | _cell(0.022) | _widths(0.4)),
    # A start whose sum of squares is less than twice that of the best fit.
    'close': Case(start={'scale': 29.9, 'zero': TRUTH['zero']}),
    # Plates that lie flat, in a project that does not say so.
    'oriented': Case(truth={'r': 0.7}, start=NEAR),
    'oriented-neutral': Case(truth={'r': 0.7}, start=NEAR, neutral=True),
    'near-neutral': Case(start=NEAR, neutral=True),
    # Displacements along each axis. The one along c is clearly below zero, which is no
    # displacement at all, and the peaks have a clear Lorentzian part.
    'tensor': Case(
        truth={'b11': 0.6, 'b33': -0.6, 'x': 0.12, 'y': 0.1},
        start=NEAR | {'b11': 0.5, 'b33': 0.4, 'x': 0.09, 'y': 0.13},
    ),
    # A second phase: weak, and only looked for.
    'weak-phase': Case(truth={'other': 4.0}, start=NEAR | {'other': 1.0, 'other_a': 3.551}),
    # A flat plate in X-rays: with a rough surface, which takes B clearly below zero while the
    # project does not say so, and with a smooth one.
    'rough': Case(
        truth=XRAY | {'rough_a': 0.3, 'rough_b': 0.3}, start=NEAR | XRAY_START, xray=True
    ),
    'smooth': Case(truth=XRAY, start=NEAR | XRAY_START, xray=True),
    # A rough surface that the pattern hardly shows, and a term of it that says nothing.
    'hardly-rough': Case(
        truth=XRAY | {'adp_iso': 0.05, 'rough_a': 0.9, 'rough_b': 0.3},
        start=NEAR | XRAY_START,
        xray=True,
    ),
    'again-absent-phase': Case(
        start=NEAR | {'z': 0.33, 'other': 1.0, 'other_a': 3.6} | _cell(0.05) | _widths(8)
    ),
    'absent-phase': Case(start=NEAR | {'other': 1.0, 'other_a': 3.551}),
}


NEUTRAL = """_absorption.type cylinder-hewat
_absorption.mu_r 0

loop_
_preferred_orientation.structure_id
_preferred_orientation.march_r
_preferred_orientation.index_h
_preferred_orientation.index_k
_preferred_orientation.index_l
_preferred_orientation.march_random_fract
fe 1 0 0 1 0

"""
ALONG_AXES = """
loop_
_atom_site_aniso.id
_atom_site_aniso.adp_11
_atom_site_aniso.adp_22
_atom_site_aniso.adp_33
_atom_site_aniso.adp_12
_atom_site_aniso.adp_13
_atom_site_aniso.adp_23
Fe {b11:.10g} {b11:.10g} {b33:.10g} 0 0 0
"""


def _experiment(case):
    begin = case.begin
    rows = '\n'.join(
        f'{angle:.10g} {value:.10g} {sigma:.10g}'
        for angle, value, sigma in zip(case.angles, *case.observations(), strict=True)
    )
    second = f'\nother {begin["other"]:.10g}' if begin['other'] else ''
    if case.xray:
        probe = 'xray\n_experiment_type.scattering_type bragg\n_experiment_type.dimensionality 1d'
        source = 'xray_form_factor it1992\n_scattering_source.xray_dispersion none'
        beam = (
            '_instrument.setup_polarization_coefficient 0.5\n'
            '_instrument.setup_monochromator_twotheta 0\n'
        )
    else:
        probe = (
            'neutron\n_experiment_type.scattering_type bragg\n'
            '_experiment_type.dimensionality 1d\n_experiment_type.polarisation unpolarised'
        )
        source, beam = 'neutron_scattering_length sears1992', ''
    return f"""data_bank

_edi.schema_version 6

_experiment_type.sample_form powder
_experiment_type.beam_mode "constant wavelength"
_experiment_type.radiation_probe {probe}

_scattering_source.{source}

_peak_profile.cutoff_widths 1000
_peak_profile.function cwl_tch_pseudo_voigt
_instrument_profile.broad_gauss_u {begin['u']:.10g}
_instrument_profile.broad_gauss_v {begin['v']:.10g}
_instrument_profile.broad_gauss_w {begin['w']:.10g}
_instrument_profile.broad_lorentz_x {begin['x']:.10g}
_instrument_profile.broad_lorentz_y {begin['y']:.10g}
_instrument.setup_wavelength {patterns.WAVELENGTH}
{beam}_instrument.calib_twotheta_offset {begin['zero']:.10g}

loop_
_linked_structure.structure_id
_linked_structure.scale
fe {begin['scale']:.10g}{second}

{NEUTRAL if case.neutral else ''}_background.type polynomial
_background.origin {MIDDLE:g}
_background_estimate.mode manual

loop_
_background.id
_background.order
_background.coef
1 0 {begin['level']:.10g}
2 1 {begin['slope']:.10g}

loop_
_data.two_theta
_data.intensity_meas
_data.intensity_meas_su
{rows}
"""


def _structure(case):
    begin = case.begin
    source = ROOT / 'tests/fixtures/projects/pd-neut-tof_fe_pseudo-voigt/project/structures/fe.edi'
    text = source.read_text(encoding='utf-8')
    for name, term in (('a', 'a'), ('b', 'a'), ('c', 'c')):
        text = text.replace(
            f'_cell.length_{name} 2.886', f'_cell.length_{name} {begin[term]:.10g}'
        )
    text = text.replace('"I m -3 m"', '"P 4/m m m"').replace('it_number 229', 'it_number 123')
    row = f'Fe Fe 0 0 {begin["z"]:.10g} g 2 1 {begin["adp_iso"]:.10g} Biso'
    if 'b33' in begin:
        row = row.replace('Biso', 'Bani')
        text += ALONG_AXES.format(b11=begin['b11'], b33=begin['b33'])
    return text.replace('Fe Fe 0 0 0 a 2 1 1.71513 Biso', row)


def _without_atoms(text):
    """Return the structure file with only its cell and symmetry known."""
    head, _ = text.split('loop_\n_atom_site.id')
    return head.replace('_cell.', '_structure.calc_method pawley\n\n_cell.', 1)


def _other(length):
    """Return the structure file of the second phase."""
    source = ROOT / 'tests/fixtures/projects/pd-neut-tof_fe_pseudo-voigt/project/structures/fe.edi'
    text = source.read_text(encoding='utf-8').replace(' 2.886', f' {length:.10g}')
    text = text.replace('data_fe', 'data_other').replace('1.71513', str(OTHER_B))
    text = text.replace('"I m -3 m"', '"P m -3 m"').replace('it_number 229', 'it_number 221')
    return text.replace('Fe Fe 0 0 0 a 2 1', 'Fe Fe 0 0 0 a 1 1')


def project_files(name):
    """Return the case's project files by their path; nothing in them is marked free."""
    if name in pulsed.PATTERNS:
        return pulsed.project_files(name)
    if name == 'absorbed':
        return negative.project_files('angle-corrected')
    case = CASES['near' if name == 'no-atoms' else name]
    return files_of(case, name)


def files_of(case, name):
    """Return the files of a project that starts as `case` says and has its pattern."""
    structure = _structure(case)
    texts = {
        'project.edi': f'_edi.schema_version 3\n\n_metadata.name {name}\n',
        'structures/fe.edi': _without_atoms(structure) if name == 'no-atoms' else structure,
        'experiments/bank.edi': _experiment(case),
        'analysis/analysis.edi': '_edi.schema_version 3\n\n_fitting_mode.type single\n',
    }
    if case.begin['other']:
        texts['structures/other.edi'] = _other(case.begin['other_a'])
    return {path: text.encode() for path, text in texts.items()}
