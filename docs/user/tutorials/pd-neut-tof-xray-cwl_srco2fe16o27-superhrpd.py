"""5.10. Refine four patterns for a W-type hexaferrite."""
# %% [markdown]
# # 5.10. Refine four patterns for a W-type hexaferrite
#
# Level Advanced.
#
# Other interfaces: [App](https://easydiffraction.org/application/tutorials/lessons/5.10/) ·
# [Command line](https://easydiffraction.org/cli/tutorials/lessons/5.10/)
#
# **Before this** [5.7. Fit by symmetry
# modes](https://easydiffraction.org/python/tutorials/lessons/5.7/)
#
# ## What you will learn
#
# - Use three time-of-flight neutron banks and one synchrotron pattern in a joint fit.
# - Follow shared magnetic moments and separate neutron and X-ray cells.
# - Compare each bank on the same weights with the released TOPAS curves.

# %% [markdown]
# ## Starting state
#
# Download [the fitted hexaferrite
# project](https://easydiffraction.org/assets/lessons/hexaferrite_superhrpd.zip) and extract the
# folder `hexaferrite_superhrpd`. The deposited data are from Mørch and Christensen. The instrument
# profile was refined from those data because the supplement does not include its parameters.
#
# - Case `pd-neut-tof-xray-cwl_srco2fe16o27-superhrpd`: `project.edi`, `analysis/analysis.edi`,
# `experiments/high_angle.edi`, `experiments/ninety_degree.edi`, `experiments/low_angle.edi`,
# `experiments/sxrd.edi`, `structures/CoFe2O4_Magnetic_0.edi`,
# `structures/CoFe2O4_Synchrotron_0.edi`, `structures/SrCo2Fe16O27_Magnetic_0.edi`,
# `structures/SrCo2Fe16O27_Synchrotron_0.edi`

# %% [markdown]
# ## Steps

# %%
import easydiffraction as edi

# %% [markdown]
# <a id="step-01"></a>1. Open the fitted four-pattern project.

# %%
project = edi.Project.load('hexaferrite_superhrpd')
print(f'Fitting mode: {project.analysis.fitting_mode}')

# %% [markdown]
# <a id="step-02"></a>2. Identify the shared magnetic model and the four datasets. The hexaferrite
# is Cm'cm' (BNS 63.464). Selected cobalt moment components are tied to 0.6 times their iron
# counterparts. The spinel basal cell lengths stay equal within each radiation model. The published
# atomic coordinates, occupancies and displacement parameters stay fixed.

# %%
hexaferrite = project.structures['SrCo2Fe16O27_Magnetic_0']
print(f'Hexaferrite BNS: {hexaferrite.space_group_magn["number_bns"]}')
for experiment in project.experiments:
    print(experiment.name)

# %% [markdown]
# <a id="step-03"></a>3. Run the joint refinement and read the pattern residuals. The joint
# refinement uses all 173,149 released observations with their deposited weights. One scale per
# phase is refined for each bank. First hold the two hexaferrite c lengths while the other free
# parameters settle. Then release those two lengths for the final joint fit.

# %%
synchrotron = project.structures['SrCo2Fe16O27_Synchrotron_0']
hexaferrite.cell.length_c.free = False
synchrotron.cell.length_c.free = False
first_fit = project.analysis.fit()
print(f'Joint Rwp with hexaferrite c held: {100 * first_fit.rwp:.2f}%')
project.display.fit.results()
project.display.pattern('high_angle')
project.display.pattern('ninety_degree')
project.display.pattern('low_angle')
project.display.pattern('sxrd')

hexaferrite.cell.length_c.free = True
synchrotron.cell.length_c.free = True
fit = project.analysis.fit()
print(f'Joint Rwp: {100 * fit.rwp:.2f}%')
for bank in fit.banks:
    print(f'{bank.name}: {100 * bank.rwp:.3f}%')
project.display.fit.results()
project.display.pattern('high_angle')
project.display.pattern('ninety_degree')
project.display.pattern('low_angle')
project.display.pattern('sxrd')

# %% [markdown]
# ## Result
#
# - High-angle neutron, Edi 6.871% and TOPAS 7.037%.
# - 90° neutron, Edi 3.858% and TOPAS 3.854%.
# - Low-angle neutron, Edi 4.985% and TOPAS 4.226%.
# - Synchrotron X-ray, Edi 11.224% and TOPAS 12.162%.
# - Joint, Edi 6.649% and TOPAS 6.949%.

# %% [markdown]
# ## Next
#
# [6.1. Two phases in one pattern](https://easydiffraction.org/python/tutorials/lessons/6.1/)
