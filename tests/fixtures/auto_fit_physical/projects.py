"""Projects whose best fit has a value that no specimen or instrument can have.

At the end of Auto fit such a value is held at its limit and everything else is fitted once more.
Truth, best fit and the best fit with the value held come from textbook formulas:

- tests/fixtures/auto_fit_rule/patterns.py for a crystal and for powder peaks;
- tests/fixtures/auto_fit_groups for the powder pattern with a second phase, and with a
  pseudo-Voigt whose mixing lies outside 0 to 1;
- neutron scattering lengths of iron and chromium: V. F. Sears, Neutron News 3, 26 (1992).
"""

import math
from dataclasses import dataclass, field, replace

import numpy as np

from tests.fixtures.auto_fit_groups import mixing, projects
from tests.fixtures.auto_fit_negative import projects as negative
from tests.fixtures.auto_fit_negative.projects import CHROMIUM
from tests.fixtures.auto_fit_rule import patterns
from tests.fixtures.auto_fit_rule.projects import D_MIN, TIME, TIMES, experiment_text, iron_text

ATOMS = {'fe_b': 'Fe', 'cr_b': 'Cr'}
WIDTHS = ('u', 'v', 'w')


def _indices():
    """Return the crystal's reflections: h k l and d, iron at 0 0 0 and chromium at the centre.

    Few of them have the two atoms out of phase, so what one B takes from the intensities the
    other can give back.
    """
    found = {}
    for h in range(7):
        for k in range(h + 1):
            for index in range(k + 1):
                square = h * h + k * k + index * index
                d = patterns.CELL / math.sqrt(square) if square else 0
                if d >= (1.2 if (h + k + index) % 2 else 0.55):
                    found[square] = ((h, k, index), d)
    return [found[square] for square in sorted(found)]


REFLECTIONS = _indices()


def _crystal(*, scale, fe_b, cr_b):
    def amplitude(length, adp_iso, d):
        return length / 10 * math.exp(-adp_iso / (4 * d * d))

    return np.array([
        scale
        * (amplitude(patterns.LENGTH, fe_b, d) + (-1) ** sum(hkl) * amplitude(CHROMIUM, cr_b, d))
        ** 2
        for hkl, d in REFLECTIONS
    ])


def _second_phase(**values):
    return projects.calculate(projects.ANGLES, **projects.TRUTH | values)


def _mixed(*, eta_0, eta_1=0.0, **values):
    return mixing.calculate(projects.ANGLES, eta_0, eta_1, **projects.TRUTH | values)


def _pulsed(*, scale, rise_0, sigma_0, sigma_1):
    return patterns.time_of_flight(
        TIMES,
        patterns.strengths(D_MIN['time'], TIME['adp_iso']),
        scale=scale,
        background=20,
        rise=(rise_0, 0),
        decay=(0.03, 0),
        sigma=(sigma_0, sigma_1, 0),
    )


@dataclass(frozen=True)
class Case:
    """One pattern: its truth, where the project starts, what is ticked and what ends held."""

    calculate: object
    truth: dict
    start: dict
    held: dict
    # What the project has fixed at another value than the truth.
    fixed: dict = field(default_factory=dict)
    # The end of the pattern at which the mixing touches a limit: its angle and that limit.
    touches: tuple = ()

    @property
    def free(self):
        return tuple(self.start)

    def observations(self):
        """Return the pattern of the truth, each point off by one sigma, up and down in turn."""
        pure = self.calculate(**self.truth)
        sigma = np.sqrt(np.maximum(pure, 1))
        return pure + sigma * np.where(np.arange(len(pure)) % 2, -1.0, 1.0), sigma

    def sum_at(self, **values):
        observed, sigma = self.observations()
        left = (observed - self.calculate(**self.truth | self.fixed | values)) / sigma
        return float(left @ left)

    def limited(self):
        """Fit with the values at their limits; return values, uncertainties and sum."""
        if not self.touches:
            return self.best(**self.held)
        angle, limit = self.touches

        def model(**values):
            tied = {'eta_0': limit - values['eta_1'] * angle}
            return self.calculate(**self.truth | values | tied)

        free = {name: self.truth[name] for name in self.free if name != 'eta_0'}
        values, uncertainties, total = patterns.least_squares(model, free, *self.observations())
        return values | {'eta_0': limit - values['eta_1'] * angle}, uncertainties, total

    def first_end(self):
        """Fit with the mixing at its limit at the last angle only, as `limited` returns it."""
        end = (float(projects.ANGLES[-1]), 1.0)
        return replace(self, held={}, touches=end).limited()

    def best(self, **held):
        """Fit the free terms but the held ones; return values, uncertainties and sum."""
        return patterns.least_squares(
            lambda **values: self.calculate(**self.truth | self.fixed | held | values),
            {name: self.truth[name] for name in self.free if name not in held},
            *self.observations(),
        )


SHAPE = {name: projects.TRUTH[name] for name in ('scale', 'adp_iso', *WIDTHS)}
# The slope of a mixing that is 0 at the first point of the pattern and 1 at the last one.
ACROSS = float(1 / (projects.ANGLES[-1] - projects.ANGLES[0]))
CLOSE = {'scale': 29.0, 'adp_iso': 0.45, 'u': 0.13, 'v': -0.085, 'w': 0.065}
CASES = {
    # Iron at zero takes chromium below zero, where it was not before.
    'two-atoms': Case(
        _crystal,
        {'scale': 1000.0, 'fe_b': -0.2, 'cr_b': 0.05},
        {'scale': 950.0, 'fe_b': 0.3, 'cr_b': 0.3},
        {'fe_b': 0.0, 'cr_b': 0.0},
    ),
    'scale': Case(
        _second_phase,
        {'scale': 30.0, 'level': 20.0, 'slope': 6.0, 'other': -0.05},
        {'scale': 29.0, 'level': 21.0, 'slope': 5.0, 'other': 0.1},
        {'other': 0.0},
    ),
    'mixing-above': Case(_mixed, SHAPE | {'eta_0': 1.1}, CLOSE | {'eta_0': 0.8}, {'eta_0': 1.0}),
    'mixing-below': Case(_mixed, SHAPE | {'eta_0': -0.02}, CLOSE | {'eta_0': 0.1}, {'eta_0': 0.0}),
    # Outside at one end of the pattern: there the mixing ends just at the limit.
    'mixing-slope-above': Case(
        _mixed,
        SHAPE | {'eta_0': 0.5, 'eta_1': 0.0055},
        CLOSE | {'eta_0': 0.6, 'eta_1': 0.001},
        {},
        touches=(float(projects.ANGLES[-1]), 1.0),
    ),
    'mixing-slope-below': Case(
        _mixed,
        SHAPE | {'eta_0': -0.15, 'eta_1': 0.006},
        CLOSE | {'eta_0': 0.1, 'eta_1': 0.001},
        {},
        touches=(float(projects.ANGLES[0]), 0.0),
    ),
    # Outside at both ends: the line goes from the one limit to the other.
    'mixing-slope-both': Case(
        _mixed,
        SHAPE | {'eta_0': -0.25, 'eta_1': 0.012},
        CLOSE | {'eta_0': 0.2, 'eta_1': 0.001},
        {'eta_0': -float(projects.ANGLES[0]) * ACROSS, 'eta_1': ACROSS},
    ),
    # The project's rise is too slow, which narrower peaks make good. The width goes below zero at
    # the shortest d, and sigma_0 is the term that is hardly determined.
    'sigma': Case(
        _pulsed,
        {'scale': 300.0, 'rise_0': 0.3, 'sigma_0': 5.0, 'sigma_1': 60.0},
        {'scale': 290.0, 'sigma_0': 20.0, 'sigma_1': 60.0},
        {'sigma_0': 0.0},
        fixed={'rise_0': 0.1},
    ),
}


def _crystal_files(case):
    rows = '\n'.join(
        f'{i} {" ".join(map(str, hkl))} {value:.10g} {sigma:.10g}'
        for i, ((hkl, _), value, sigma) in enumerate(
            zip(REFLECTIONS, *case.observations(), strict=True), start=1
        )
    )
    start = case.start
    experiment = f"""data_bank
_edi.schema_version 3
_experiment_type.sample_form "single crystal"
_experiment_type.beam_mode "constant wavelength"
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_experiment_type.polarisation unpolarised
_scattering_source.neutron_scattering_length sears1992
_instrument.setup_wavelength 0.8

loop_
_linked_structure.structure_id
_linked_structure.scale
fe {start['scale']}

loop_
_refln.id
_refln.index_h
_refln.index_k
_refln.index_l
_refln.intensity_meas
_refln.intensity_meas_su
{rows}
"""
    text = iron_text(start['fe_b'])
    row = f'Fe Fe 0 0 0 a 2 1 {start["fe_b"]} Biso'
    assert row in text, 'The iron file has its one atom'
    atoms = f'Fe Fe 0 0 0 a 1 1 {start["fe_b"]} Biso\nCr Cr 0.5 0.5 0.5 b 1 1 {start["cr_b"]} Biso'
    text = text.replace(row, atoms).replace('"I m -3 m"', '"P m -3 m"')
    return {
        'structures/fe.edi': text.replace('it_number 229', 'it_number 221').encode(),
        'experiments/bank.edi': experiment.encode(),
    }


def _powder_files(name, case):
    if name == 'sigma':
        text = experiment_text('time', TIME | case.start | case.fixed, case.observations())
        return {
            'structures/fe.edi': iron_text(TIME['adp_iso']).encode(),
            'experiments/bank.edi': text.encode(),
        }
    if name == 'scale':
        start = case.start | {'zero': projects.TRUTH['zero']}
        projects.CASES[name] = projects.Case(truth={'other': case.truth['other']}, start=start)
        try:
            return projects.project_files(name)
        finally:
            del projects.CASES[name]
    start = {'zero': projects.TRUTH['zero'], 'level': projects.TRUTH['level']}
    start |= {'slope': projects.TRUTH['slope']} | {n: projects.TRUTH[n] for n in ('a', 'c', 'z')}
    start |= {term: case.start[term] for term in SHAPE}
    files = mixing.project_files(
        case.truth['eta_0'], start=start, along_angle=case.truth.get('eta_1', 0.0)
    )
    text = files['experiments/bank.edi'].decode()
    for number in '01':
        value = {'0': 0.5, '1': 0}[number]
        old = f'_peak_profile.mixing_eta_{number} {value}\n'
        assert old in text, 'The project has both terms of the mixing'
        new = case.start.get(f'eta_{number}', 0)
        text = text.replace(old, f'_peak_profile.mixing_eta_{number} {new}\n')
    return files | {'experiments/bank.edi': text.encode()}


def project_files(name):
    """Return the case's project files by their path; nothing in them is marked free."""
    if name in {'crystal-negative', 'time-absorbed'}:
        return negative.project_files(name)
    if name == 'rough':
        return projects.project_files(name)
    case = CASES[name]
    head = {
        'project.edi': f'_edi.schema_version 3\n\n_metadata.name {name}\n'.encode(),
        'analysis/analysis.edi': b'_edi.schema_version 3\n\n_fitting_mode.type single\n',
    }
    return head | (_crystal_files(case) if name == 'two-atoms' else _powder_files(name, case))
