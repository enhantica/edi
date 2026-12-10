"""Magnetic symmetry-mode fit: Ho₂BaNiO₅, D1B."""
# %% [markdown]
# # Magnetic symmetry-mode fit: Ho₂BaNiO₅, D1B
#
# Fit the magnetic order of Ho₂BaNiO₅ to the D1B neutron powder pattern in FullProf's example
# collection. The pattern includes both nuclear and magnetic reflections. Two propagation
# vectors of the Immm parent, k₁ = (½, 0, ½) and k₂ = (-½, 0, ½), define the magnetic supercell.

# %%
import easydiffraction as edi

# %% [markdown]
# ## Load the project
#
# The project includes the Immm parent and the P_a2_1/c magnetic child in the 2a x b x 2c
# supercell. The experiment uses the child, which calculates both the nuclear and magnetic
# contributions. The parent is available for exploring other magnetic candidates.

# %%
project_path = edi.download_data('pd-neut-cwl_ho2banio5-d1b', destination='data')
project = edi.Project.load(project_path)
structure = project.structures['Ho2BaNiO5_14_80']
experiment = project.experiments['pattern']

# %%
print(structure.space_group_magn['number_bns'])
print(structure.parent_space_group['child_transform_pp_abc'])
print(structure.parent_propagation_vector['k1'].kxkykz)
print(structure.parent_propagation_vector['k2'].kxkykz)

# %%
project.display.structure('Ho2BaNiO5_14_80')

# %% [markdown]
# ## Fit the mode amplitudes
#
# The six magnetic modes give the x, y and z components of the Ho and Ni moments. The two
# modes along b belong to one arm of the star and the four in the ac plane belong to the
# other. The atomic moments follow the amplitudes when the fit changes them. The scale,
# background, zero shift and peak widths can also adjust. Hold the pseudo-Voigt mixing
# parameter η during the first fit, then free it in the second fit.

# %%
experiment.peak_profile.mixing_eta_0.free = False
project.display.parameters.free()

# %%
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('pattern')

# %%
experiment.peak_profile.mixing_eta_0.free = True
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('pattern')

# %% [markdown]
# The fit gives Rwp near 5.49%. FullProf gives 5.52% using Fourier coefficients for the
# same magnetic order. The catalogue's provenance compares those coefficients in a common
# domain and gives their uncertainties.

# %%
project.report.save_html('pd-neut-cwl_ho2banio5-d1b.html')

# %% [markdown]
# ## Compare with one arm
#
# Modes 1 and 4 carry the b components on Ho and Ni. Fixing both to zero leaves the
# ac-plane order from the other arm. Refit the same pattern in the same supercell and
# compare the residual. With these data, the b components are weakly determined.

# %%
amplitudes = [
    parameter
    for parameter in structure.parameters
    if (parameter.name, parameter.units) == ('value', 'bohr_magnetons')
]
amplitudes[0].free = False
amplitudes[0].value = 0
amplitudes[3].free = False
amplitudes[3].value = 0
project.analysis.fit()
project.display.fit.results()

# %%
project.display.pattern('pattern')
