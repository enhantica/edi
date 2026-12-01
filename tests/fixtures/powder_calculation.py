"""Use a short Pawley fit on a disposable copy of the full published pattern."""

from pathlib import Path
from shutil import copyfile

PAWLEY_EXAMPLE = 'pd-xray-cwl_pbso4-lab_pawley'
PAWLEY_TEST_ANALYSIS = Path(__file__).with_suffix('') / 'pawley-analysis.edi'


def use_pawley_test_stop(project):
    # One accepted step already meets the committed FullProf bounds and gives intensity s.u.
    # The published catalogue still uses the original project's stopping conditions.
    copyfile(PAWLEY_TEST_ANALYSIS, project / 'analysis' / 'analysis.edi')
