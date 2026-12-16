# %% [markdown]
# # SrCo2Fe16O27 — three neutron TOF banks and synchrotron X-rays — TOPAS
#
# A W-type hexaferrite with a CoFe2O4 spinel impurity, both magnetic, against three SuperHRPD
# time-of-flight banks and one synchrotron pattern. The neutron banks share the two magnetic
# structures. The synchrotron pattern uses nuclear copies of them with their own cells, because
# the sample temperatures differ.
#
# **The reference** is external: the calculated TOPAS profiles that M. I. Mørch and
# M. Christensen released with their paper, *J. Appl. Cryst.* **56**, 597 (2023),
# [doi:10.1107/S1600576723002133](https://doi.org/10.1107/S1600576723002133). edi calculates the
# saved joint refinement of the same 173,149 observations, with nothing fitted here.
#
# **The two models are not the same.** The supplement does not give TOPAS's instrument profile,
# so edi's profiles, scales, backgrounds and cells were refined on these data. The curves
# therefore agree closely but not exactly, and the comparison asks:
#
# - does the TOPAS curve give the R-factor the guide states for it;
# - do the two curves differ by less than the TOPAS curve differs from the measurement;
# - is edi's R-factor close to that of TOPAS on the same points and weights?

# %%
import tempfile
import zipfile
from pathlib import Path

import numpy as np

from edi import Project
from edi import verification as verify

# %% [markdown]
# ## Load the refined project and the TOPAS curves

# %%
ROOT = Path(verify.bundled_reference_dir()).parents[2]
ARCHIVE = ROOT / 'website/surfaces/docs/assets/lessons/hexaferrite_superhrpd.zip'
TOPAS_DIR = ROOT / 'knowledge/verification/topas/pd-neut-tof-xray-cwl_srco2fe16o27'

# Rwp in % of the released TOPAS curves.
TOPAS_RWP = {'high_angle': 7.037, 'ninety_degree': 3.854, 'low_angle': 4.226, 'sxrd': 12.162}
# A ceiling on how far edi's Rwp may lie above that of TOPAS, in percentage points. It guards
# against a regression: the low-angle bank, the largest, is 0.76 above.
MAX_RWP_EXCESS = 1.0

work = Path(tempfile.mkdtemp())
with zipfile.ZipFile(ARCHIVE) as archive:
    archive.extractall(work)
project = Project.load(str(work / 'hexaferrite_superhrpd'))
topas = {bank: np.loadtxt(TOPAS_DIR / f'{bank}.txt.gz') for bank in TOPAS_RWP}

# %% [markdown]
# ## Calculate the four patterns

# %%
project.analysis.calculate()


def weighted_difference(bank: str, first: np.ndarray, second: np.ndarray) -> float:
    """Return the weighted difference of two curves in % of the measured pattern, as Rwp is."""
    data = project.experiments[bank].data
    su = np.asarray(data.intensity_meas_su)
    measured = np.asarray(data.intensity_meas)
    return 100 * float(
        np.sqrt(np.sum(((first - second) / su) ** 2) / np.sum((measured / su) ** 2))
    )


# %% [markdown]
# ## Compare each pattern with TOPAS

# %%
failures = []
print('Pattern         Rwp TOPAS   Rwp edi   edi against TOPAS')
for bank, stated in TOPAS_RWP.items():
    data = project.experiments[bank].data
    measured = np.asarray(data.intensity_meas)
    calculated = np.asarray(data.intensity_calc)
    topas_rwp = weighted_difference(bank, measured, topas[bank])
    edi_rwp = weighted_difference(bank, measured, calculated)
    between = weighted_difference(bank, calculated, topas[bank])
    print(f'{bank:<14} {topas_rwp:9.3f}% {edi_rwp:8.3f}% {between:10.3f}%')
    if abs(topas_rwp - stated) > 0.001:
        failures.append(f'{bank}: the TOPAS curve gives {topas_rwp:.3f}%, not {stated}%')
    if not between < topas_rwp:
        failures.append(f'{bank}: edi and TOPAS differ by more than TOPAS and the measurement')
    if not edi_rwp < topas_rwp + MAX_RWP_EXCESS:
        failures.append(f'{bank}: Rwp {edi_rwp:.3f}% is too far above {topas_rwp:.3f}%')
if failures:
    raise ValueError('; '.join(failures))

# %%
for bank in TOPAS_RWP:
    experiment = project.experiments[bank]
    verify.plot_pattern_comparison(
        experiment,
        reference=topas[bank],
        candidate=np.asarray(experiment.data.intensity_calc),
        reference_label='TOPAS',
        candidate_label=verify.engine_label('crysta'),
    )
