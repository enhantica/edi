---
category_glyph: "\ue25d"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#57949;</span> Polyhedra

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Define the polyhedra

The **Polyhedra** button in the structure view's toolbar shows or hides the coordination polyhedra. On **Structure → Settings**, expand **Polyhedra** to say how they are built:

- **Centre atoms** and **Corner atoms** take element symbols, such as `Co, Si` and `O`. Left empty, the anions (N, O, F, S, Cl, Se, Br, Te, I) are the corners and the centres are chosen as in the literature: each cation's first shell holds the anions within 1.3 times its nearest cation–anion distance. A cation with 4 to 6 of them is a centre, so tetrahedra, pyramids and octahedra are drawn. A centre whose corners all lie in one plane, such as the four of a square, encloses no volume: no polyhedron is drawn and it stays a plain atom. A cation with 7 or more stays a sphere, such as the A site of a perovskite. When no cation has 4 to 6, the element of the cation with the fewest is the centre. The empty field shows, greyed, the elements chosen.
- **Max distance** is the longest centre-to-corner distance in Å. At 0, the corners are the centre's first shell. A pair with its own row in the [bond settings](bonds.md) table uses that range instead, or has no corners when the pair is off.
- **Colour** draws each polyhedron in its centre atom's colour or in grey, **Opacity** runs from 0 (clear) to 1 (solid), and **Extent** draws the polyhedra inside the cell or each one whole for every centre in the cell.

A polyhedron is drawn round each centre atom with at least four corner atoms near it that do not all lie in one plane, as the convex shape through those corners. So a polyhedron disappears when a narrower range leaves its centre fewer than four corners, or only corners in one plane. Before 26.19 every cation was a centre by default; a project that relied on that sets **Centre atoms**. These settings change the picture only, not the crystallographic model, and they last for the session.
