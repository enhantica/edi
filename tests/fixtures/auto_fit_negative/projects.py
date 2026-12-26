"""Projects whose isotropic displacement B a fit takes below zero, and why.

A B below zero is judged once, at the end of Auto fit. Within two standard uncertainties of zero,
and with F at most 4, it is held at 0. Clearly below zero it stays and is warned about, because
something else is missing from the model. Truth and best fit come from textbook formulas:

- absorption in a cylinder: A. W. Hewat, Acta Cryst. A35, 248 (1979);
- surface roughness: P. Suortti, J. Appl. Cryst. 5, 325 (1972), equal to 1 at 180 degrees;
- X-ray form factor of iron: International Tables for Crystallography C, table 6.1.1.4;
- neutron scattering lengths of iron and chromium: V. F. Sears, Neutron News 3, 26 (1992).
"""

import math
from dataclasses import dataclass, field

import numpy as np

from tests.fixtures.auto_fit_rule import patterns
from tests.fixtures.auto_fit_rule.projects import (
    ANGLES,
    CRYSTAL,
    D_MIN,
    TIMES,
    experiment_text,
    iron_text,
)

CHROMIUM = 3.635  # fm
IRON = ((11.7695, 4.7611), (7.3573, 0.3072), (3.5222, 15.3535), (2.3045, 76.8805))
IRON_CONSTANT = 1.0369
ROUGH = 0.2  # Suortti's a, in every rough case
# a and c of the tetragonal cell, iron at 0 0 z and 0 0 -z. No reflection lies just outside the
# measured range, because the engine leaves the tail of such a peak out.
LONG = {'angle': (3.0, 4.15), 'time': (3.05, 5.05)}


def _cylinder(sine_squared, radius):
    """Return the transmission of a cylinder for its absorption coefficient times radius."""
    first = 1.7133 - 0.0368 * sine_squared
    second = 0.0927 + 0.375 * sine_squared
    return math.exp(-first * radius + second * radius**2)


def cylinder_by_time(d, loss):
    """Return the transmission at one d for the absorption at a wavelength of 1 angstrom."""
    sine = math.sin(math.radians(patterns.BANK / 2))
    return _cylinder(sine**2, loss * 2 * d * sine)


def _rough(sine, depth):
    """Return the part of the intensity a rough flat surface leaves."""
    return (ROUGH + (1 - ROUGH) * math.exp(-depth / sine)) / (
        ROUGH + (1 - ROUGH) * math.exp(-depth)
    )


def _iron_factor(d):
    return IRON_CONSTANT + sum(a * math.exp(-b / (4 * d * d)) for a, b in IRON)


def _tetragonal(kind, adp_iso, z):
    """Return d and multiplicity times F squared for iron at 0 0 z and 0 0 -z in P 4/m m m."""
    a, c = LONG[kind]
    d_min = D_MIN[kind]
    found = {}
    across, along = int(a / d_min) + 1, int(c / d_min) + 1
    for h in range(-across, across + 1):
        for k in range(-across, across + 1):
            for index in range(-along, along + 1):
                square = (h * h + k * k) / a**2 + index**2 / c**2
                if square and square * d_min**2 <= 1:
                    key = (h * h + k * k, index * index)
                    count = found.get(key, (0, 0))[0]
                    found[key] = (count + 1, 1 / math.sqrt(square))
    return [
        (
            d,
            count
            * patterns.intensity(d, adp_iso)
            * math.cos(2 * math.pi * math.sqrt(key[1]) * z) ** 2,
        )
        for key, (count, d) in sorted(found.items())
    ]


def _correction(kind, d, loss):
    """Return what multiplies multiplicity times F squared of iron's nuclei at one d."""
    if kind == 'time':
        return cylinder_by_time(d, loss)
    sine = patterns.WAVELENGTH / (2 * d)
    if kind == 'angle':
        return _cylinder(sine**2, loss)
    polarised = (1 + math.cos(2 * math.asin(sine)) ** 2) / 2
    return (_iron_factor(d) / (patterns.LENGTH / 10)) ** 2 * polarised * _rough(sine, loss)


def _peaks(kind, *, adp_iso, loss, z=None, chromium=0.0):
    d_min = D_MIN['time' if kind == 'time' else 'angle']
    found = patterns.strengths(d_min, adp_iso) if z is None else _tetragonal(kind, adp_iso, z)
    mixed = 1 - chromium + chromium * CHROMIUM / patterns.LENGTH
    return [(d, strength * mixed**2 * _correction(kind, d, loss)) for d, strength in found]


def _pattern(kind, *, scale, background=20.0, w=0.05, **peaks):
    found = _peaks(kind, **peaks)
    if kind == 'time':
        return patterns.time_of_flight(
            TIMES,
            found,
            scale=scale,
            background=background,
            rise=(0.1, 0),
            decay=(0.03, 0),
            sigma=(100, 500, 0),
        )
    return patterns.constant_wavelength(
        ANGLES, found, scale=scale, background=background, gauss=(0, 0, w), lorentz=(0, 0)
    )


@dataclass(frozen=True)
class Case:
    """One pattern: what is true, what the project starts from and what is free."""

    kind: str
    truth: dict
    start: dict = field(default_factory=dict)
    free: tuple = ('scale', 'adp_iso')
    form: str = 'Biso'

    @property
    def begin(self):
        first = {'scale': self.truth['scale'] * 0.93, 'adp_iso': 0.5}
        return self.truth | first | self.start

    def calculate(self, **values):
        if self.kind == 'crystal':
            return patterns.single_crystal(
                CRYSTAL, scale=values['scale'], adp_iso=values['adp_iso']
            )
        return _pattern(self.kind, **values)

    def observations(self):
        """Return the pattern of the truth, each point off by one sigma, up and down in turn."""
        pure = self.calculate(**self.truth)
        sigma = np.maximum(1, np.sqrt(np.abs(pure)))
        return pure + sigma * np.where(np.arange(len(pure)) % 2, -1.0, 1.0), sigma

    def sum_at(self, **values):
        observed, sigma = self.observations()
        left = (observed - self.calculate(**self.begin | values)) / sigma
        return float(left @ left)

    def best(self, **held):
        """Fit the free terms but the held ones; return values, uncertainties and sum."""
        fixed = {k: v for k, v in self.begin.items() if k not in self.free} | held
        names = [name for name in self.free if name not in held]
        return patterns.least_squares(
            lambda **values: self.calculate(**fixed | values),
            {name: self.truth[name] for name in names},
            *self.observations(),
        )

    def f_at(self, total, held):
        """Return F of a fit that ends at `total` with `held` terms fewer than the best fit."""
        points = len(self.observations()[0])
        return patterns.f_ratio(total, self.best()[2], points, len(self.free), max(held, 1))


ANGLE = {'scale': 30.0, 'loss': 0.0}
TIME = {'scale': 300.0, 'loss': 0.0}
XRAY = {'scale': 0.2, 'loss': 0.0}
CASES = {
    # B is below zero only while another value is still wrong.
    'angle-unfinished': Case(
        'angle', ANGLE | {'adp_iso': 0.3, 'z': 0.12}, {'z': 0.15}, ('scale', 'adp_iso', 'z')
    ),
    'time-unfinished': Case(
        'time', TIME | {'adp_iso': 0.3, 'z': 0.14}, {'z': 0.18}, ('scale', 'adp_iso', 'z')
    ),
    # No displacement at all; the errors take the fit to about one uncertainty below zero.
    'angle-zero': Case('angle', ANGLE | {'adp_iso': -0.07}),
    'time-zero': Case('time', TIME | {'adp_iso': -0.07}),
    'xray-zero': Case('xray', XRAY | {'adp_iso': -0.11}),
    'crystal-zero': Case('crystal', {'scale': 100.0, 'adp_iso': -0.035}),
    # The sample absorbs, or its surface is rough, and the model does not say so.
    'angle-absorbed': Case(
        'angle', ANGLE | {'scale': 900.0, 'adp_iso': 0.15, 'loss': 0.95}, {'loss': 0.0}
    ),
    'time-absorbed': Case(
        'time', TIME | {'scale': 800.0, 'adp_iso': 0.4, 'loss': 0.32}, {'loss': 0.0}
    ),
    'xray-rough': Case('xray', XRAY | {'adp_iso': 0.4, 'loss': 0.6}, {'loss': 0.0}),
    'crystal-negative': Case('crystal', {'scale': 100.0, 'adp_iso': -0.3}),
    'crystal-negative-u': Case('crystal', {'scale': 100.0, 'adp_iso': -0.3}, form='Uiso'),
    # A negative B the user holds.
    'angle-fixed': Case('angle', ANGLE | {'adp_iso': -0.4}, {'adp_iso': -0.4}, ('scale',)),
    'crystal-fixed': Case(
        'crystal', {'scale': 100.0, 'adp_iso': -0.3}, {'adp_iso': -0.3}, ('scale',)
    ),
    # The same patterns, with the term switched on.
    'angle-corrected': Case('angle', ANGLE | {'scale': 900.0, 'adp_iso': 0.15, 'loss': 0.95}),
    'time-corrected': Case('time', TIME | {'scale': 800.0, 'adp_iso': 0.4, 'loss': 0.32}),
    'xray-corrected': Case('xray', XRAY | {'adp_iso': 0.4, 'loss': 0.6}),
    # Iron and chromium on one site.
    'angle-shared': Case(
        'angle',
        ANGLE | {'scale': 1600.0, 'adp_iso': 0.15, 'loss': 0.95, 'chromium': 0.4},
        {'loss': 0.0},
    ),
}


def _replaced(text, old, new):
    assert old in text, f'The project text has {old!r}'
    return text.replace(old, new)


def _experiment_text(case):
    """Return the experiment of the Auto fit rule's projects with this case's own terms."""
    begin = case.begin
    values = {'scale': begin['scale'], 'w': 0.05, 'x': 0, 'y': 0}
    values |= {'rise_0': 0.1, 'rise_1': 0, 'sigma_0': 100, 'sigma_1': 500, 'sigma_2': 0}
    form = 'angle' if case.kind == 'xray' else case.kind
    text = experiment_text(form, values, case.observations())
    text = _replaced(text, f'fe {begin["scale"]}\n', f'fe {begin["scale"]}()\n')
    extra = ''
    if case.kind == 'xray':
        text = _replaced(text, 'radiation_probe neutron', 'radiation_probe xray')
        text = _replaced(text, 'polarisation unpolarised', 'polarisation .')
        text = _replaced(
            text,
            '_scattering_source.neutron_scattering_length sears1992',
            '_scattering_source.xray_form_factor it1992\n_scattering_source.xray_dispersion none',
        )
        text = _replaced(
            text,
            '_instrument.calib_twotheta_offset',
            '_instrument.setup_polarization_coefficient 0.5\n'
            '_instrument.setup_monochromator_twotheta 0\n_instrument.calib_twotheta_offset',
        )
    if begin.get('loss'):
        extra = {
            'angle': '_absorption.type cylinder-hewat\n_absorption.mu_r {loss}\n',
            'time': '_absorption.type cylinder\n_absorption.abscor1 {loss}\n',
            'xray': '_surface_roughness.type suortti\n_surface_roughness.suortti_a {rough}\n'
            '_surface_roughness.suortti_b {loss}\n',
        }[case.kind].format(loss=begin['loss'], rough=ROUGH)
        text = _replaced(text, '\n_background.type', f'\n{extra}\n_background.type')
    return text


def _structure_text(case):
    begin = case.begin
    text = iron_text(begin['adp_iso'])
    row = f'Fe Fe 0 0 0 a 2 1 {begin["adp_iso"]} Biso'
    value = begin['adp_iso'] / (8 * math.pi**2) if case.form == 'Uiso' else begin['adp_iso']
    given = f'{value:.10g}' + ('()' if 'adp_iso' in case.free else '')
    part = begin.get('chromium', 0)
    rows = [f'Fe Fe 0 0 0 a 2 {1 - part:g} {given} {case.form}']
    if part:
        rows.append(f'Cr Cr 0 0 0 a 2 {part:g} {begin["adp_iso"]} Biso')
    if 'z' in begin:
        a, c = LONG[case.kind]
        for name, length in zip('abc', (a, a, c), strict=True):
            text = _replaced(
                text, f'_cell.length_{name} {patterns.CELL}', f'_cell.length_{name} {length}'
            )
        text = _replaced(text, '"I m -3 m"', '"P 4/m m m"')
        text = _replaced(text, 'it_number 229', 'it_number 123')
        rows = [f'Fe Fe 0 0 {begin["z"]}() g 2 1 {given} Biso']
    return _replaced(text, row, '\n'.join(rows))


def project_files(name):
    """Return the case's project files by their path, or none for an unknown name."""
    case = CASES.get(name)
    if case is None:
        return {}
    texts = {
        'project.edi': f'_edi.schema_version 3\n\n_metadata.name {name}\n',
        'structures/fe.edi': _structure_text(case),
        'experiments/bank.edi': _experiment_text(case),
        'analysis/analysis.edi': '_edi.schema_version 3\n\n_fitting_mode.type single\n',
    }
    return {path: text.encode() for path, text in texts.items()}
