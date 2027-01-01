"""Data files measured with the beam off: every count is zero."""

from tests.fixtures import phase_scan

FILES = ('01.xy', '02.xy', '03.xy')
# What the uncertainty column says for a count of zero: one count, zero, or nothing.
UNCERTAINTIES = {'one': '1', 'zero': '0', 'missing': ''}
BACKGROUND = ((15.0, 4.0), (90.0, 5.0))


def beam_off(uncertainty='0'):
    return ''.join(f'{x:.17g} 0 {uncertainty}'.rstrip() + '\n' for x in phase_scan.support.grid())


def scan(root, zero, mode='sequential', *, left_out=False):
    """A scan of three files; those of `zero` hold only zeros, or are not there when left out."""
    directory = phase_scan.materialize(root, mode)
    for name in zero:
        file = directory / 'experiments/scan' / name
        if left_out:
            file.unlink()
        else:
            file.write_text(beam_off())
    return directory


def alone(root):
    """One powder pattern of zeros with two free scales, and a background of two points."""
    directory = phase_scan.single(root, (1.125, 0.875), [0.0] * len(phase_scan.support.grid()))
    file = directory / 'experiments/pattern.edi'
    table = (
        '_background.type line-segment\nloop_\n_background.id\n'
        '_background.position\n_background.intensity\n'
        + ''.join(f'{i} {x:g} {y:g}\n' for i, (x, y) in enumerate(BACKGROUND, 1))
        + '\n'
    )
    marker, text = 'loop_\n_data.two_theta', file.read_text()
    assert text.count(marker) == 1, 'The project holds one measured table'
    file.write_text(text.replace(marker, table + marker))
    return directory
