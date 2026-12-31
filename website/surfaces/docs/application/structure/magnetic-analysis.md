---
category_glyph: "\ue257"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#57943;</span> Magnetic symmetry analysis

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Find the magnetic space groups

On **Structure → Tools**, expand **Magnetic symmetry analysis** and press **Magnetic symmetry analysis…**. The dialog lists the magnetic space groups the current Crystal structure allows for a propagation vector k, as a graph of groups by level or as a table, with each magnetic site's allowed moment components. Choose k from the special points of the space group or type one, tick the magnetic sites, select the groups you want and press **Add**: each becomes a [Magnetic structure](magnetic-space-group.md) of the project, with its [propagation vector](propagation-vectors.md) and [magnetic moments](magnetic-moments.md) ready to refine.

A Magnetic structure is analysed from the Crystal structure it came from: select that structure first.

## Several propagation vectors

The **k** box sets one propagation vector. For a structure described by more than one arm of the star of k, press the add button beside it (its tooltip reads **Add another arm of k's star**) and choose another arm, or set **arms** to the number of arms searched together (**all** is the whole star). Each extra arm shows as its own chip, which you can drop again. The groups listed are then those of all the chosen arms at once.

## Irreps and isotropy subgroups

Each group card has a third line with the irrep of the little group on the arm ±k and the order-parameter direction, for example mΓ1⁺ (a), when the group is the isotropy subgroup of that irrep. When it is not, the greyed line says why: the irreps its moments need together, the one irrep it sits inside, or another arm of k. The card's tooltip gives the full text. A label with `~` uses crysta's own numbering, not yet matched to ISODISTORT. The list view shows the same irrep in its **Irrep** column.

The **isotropy** box filters the groups: **Any** applies no isotropy filter, and **Only** keeps the isotropy subgroups of one irrep. The **levels** and **net moment** filters apply as well; **levels** starts at **Maximal only**, so choose **All** to see lower levels. A one-dimensional irrep gives only maximal groups, so in the graph view a shown level with no isotropy subgroup says so; lower levels need an irrep of two or more dimensions. If the irreps could not be computed for the chosen k, the cards have no irrep line, the **isotropy** box is disabled, and its tooltip gives the reason.
