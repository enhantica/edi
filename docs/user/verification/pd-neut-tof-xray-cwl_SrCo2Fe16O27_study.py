# %% [markdown]
# # SrCo2Fe16O27 — neutron TOF and synchrotron X-rays — against a published study
#
# A W-type hexaferrite with a CoFe2O4 impurity, both magnetic, in three SuperHRPD time-of-flight
# banks and one synchrotron pattern.
#
# **The reference** is the set of calculated TOPAS profiles that M. I. Mørch and M. Christensen
# released with their paper, *J. Appl. Cryst.* **56**, 597 (2023),
# [doi:10.1107/S1600576723002133](https://doi.org/10.1107/S1600576723002133). EasyDiffraction
# calculates a saved joint refinement of the same four patterns, with nothing fitted here.
#
# **The two models are not the same.** The paper's supplement does not give TOPAS's instrument
# profile, so EasyDiffraction's profiles, scales, backgrounds and cells were refined on the same
# data. The curves therefore differ by 3 to 7 %. Both include the background.

# %%
from pathlib import Path

import numpy as np

from edi import Project
from edi import verification as verify

# %% [markdown]
# ## Load the refined model and the TOPAS curves
#
# The model is the saved refinement without its measured patterns. The points are the ones the
# paper's supplement gives with each TOPAS curve.

# %%
ROOT = Path(verify.bundled_reference_dir()).parents[2]
MODEL_DIR = ROOT / 'knowledge/comparison/pd-neut-tof-xray-cwl_srco2fe16o27/model'
TOPAS_DIR = ROOT / 'knowledge/comparison/pd-neut-tof-xray-cwl_srco2fe16o27/topas'
BANKS = ('high_angle', 'ninety_degree', 'low_angle', 'sxrd')

project = Project.load(str(MODEL_DIR))
topas = {bank: np.loadtxt(TOPAS_DIR / f'{bank}.txt.gz') for bank in BANKS}
for bank in BANKS:
    axis = np.loadtxt(TOPAS_DIR / f'{bank}_axis.txt.gz')
    verify.use_reference_grid(project.experiments[bank], axis)

# %% [markdown]
# ## Calculate the four patterns
#
# The two models differ, so the check expects the curves to differ too. It stops the notebook when
# a difference grows or goes away. The pins are regression pins, the measured differences rounded
# up.

# %%
project.analysis.calculate()

PINS = {
    bank: verify.AgreementTolerances(
        max_profile_difference_percent=profile,
        max_deviation_percent=point,
        min_intensity_ratio=0.985,
        max_intensity_ratio=1.015,
        min_correlation=0.997,
    )
    for bank, profile, point in (
        ('high_angle', 3.7, 4.6),
        ('ninety_degree', 2.7, 4.1),
        ('low_angle', 3.8, 7.5),
        ('sxrd', 7.4, 5.7),
    )
}


def compare(bank: str) -> None:
    """Show one pattern beside the TOPAS curve."""
    experiment = project.experiments[bank]
    reference = verify.restrict_to_included(experiment, topas[bank])
    calc_edi = verify.restrict_to_included(experiment, experiment.data.intensity_calc)
    verify.show_pattern_comparison(
        project,
        experiment,
        reference=reference,
        candidate=calc_edi,
        reference_label='TOPAS',
    )
    verify.assert_patterns_agree(
        [(f'{verify.engine_label("crysta")} vs TOPAS', reference, calc_edi)],
        experiment=experiment,
        known_discrepancy=True,
        reason=(
            "The paper does not give TOPAS's instrument profile, so EasyDiffraction's profile, "
            'scale, background and cells were refined on the same data.'
        ),
        pins=PINS[bank],
    )


# %% [markdown]
# ## Neutrons, high-angle bank

# %%
compare('high_angle')


# %% [markdown]
# ## Neutrons, 90° bank

# %%
compare('ninety_degree')


# %% [markdown]
# ## Neutrons, low-angle bank

# %%
compare('low_angle')


# %% [markdown]
# ## Synchrotron X-rays

# %%
compare('sxrd')
