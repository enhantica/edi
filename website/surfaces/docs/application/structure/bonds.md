---
category_glyph: "\ue25c"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="geom" aria-hidden="true">&#57948;</span> Bonds

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Use this group

On **Structure → Extra**, expand **Bond settings**. Two atoms are bonded automatically when their distance is at least the **minimum distance**, at most the two covalent radii plus the **bond length margin** (0.25 Å by default), and at most 1.3 times the nearest-neighbour distance of either atom.

Below the two fields, a table lists every element pair of the structure. Each row starts at the automatic range, shown greyed. Type a minimum or a maximum, or switch the pair off, and that pair is bonded by its own range alone; the row turns black and its reset button returns it to the automatic rule. Each change is one step to undo. The rows are saved in the project file but not in a CIF file, which has no item for them.

The bonds that result are on **Structure → Info**, in the read-only **Bonds** table. See [Bond settings](../../physics/parameters.md#geom) and [Bonds](../../physics/parameters.md#geom-bond) in the parameter reference.

From Python, `structure.geom.bond_rules` holds the rows as `{("Co", "O"): (1.8, 2.3, True)}`. From the command line, `python -m edi bonds` and the standalone `edi bonds` list the pairs and set, reset or switch them off, or set the margin, and save the project:

```
edi bonds list PROJECT STRUCTURE
edi bonds set PROJECT STRUCTURE Co O 1.8 2.3
edi bonds set PROJECT STRUCTURE Ba O 0 0 --off
edi bonds reset PROJECT STRUCTURE Co O
edi bonds margin PROJECT STRUCTURE 0.3
```

<!-- gui-guide:use-this-group -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Inspect bond settings and the computed bonds.</p>
<a class="gui-image-link" href="../../assets/gui/magnetic/group-bonds.webp?v=d3b3fd714866" data-gui-dark="dff28660a7b4" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Bond settings"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Bond settings"><title>Bond settings</title><defs><clipPath id="gui-clip-group-bonds-overview-bonds-use-this-group-0-group-geom"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/magnetic/group-bonds.webp?v=d3b3fd714866" data-gui-dark="dff28660a7b4" width="1480" height="800" clip-path="url(#gui-clip-group-bonds-overview-bonds-use-this-group-0-group-geom)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="group-bonds-overview-bonds-use-this-group-0-group-geom-1" data-gui-area="sidebar" data-gui-parts="[[832,161,648,406]]" d="M833.000 166.000 Q833.000 162.000 837.000 162.000 L1475.000 162.000 Q1479.000 162.000 1479.000 166.000 L1479.000 562.000 Q1479.000 566.000 1475.000 566.000 L837.000 566.000 Q833.000 566.000 833.000 562.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[655.203125,0,72.25,77]]" d="M656.203 5.000 Q656.203 1.000 660.203 1.000 L722.453 1.000 Q726.453 1.000 726.453 5.000 L726.453 72.000 Q726.453 76.000 722.453 76.000 L660.203 76.000 Q656.203 76.000 656.203 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
