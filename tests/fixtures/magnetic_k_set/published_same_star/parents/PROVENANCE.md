# Magnetic file parent controls

The LaSrFeO₄ fixture `../2.42_LaSrFeO4_parent.cif` is reconstructed from the occupied sites and axes
in MAGNDATA entry 2.42, retained in `../2.42_LaSrFeO4.mcif`. The deposited
`a+b,-a+b,c;0,0,0` maps child coordinates `(x,y,z)` to
`(x-y,x+y,z)` in the declared I4/mmm parent. The basal length is
`5.47264 / sqrt(2)` Å and the parent c is 12.70782 Å. Fe is on 2a.
The two split equatorial oxygen entries map to equivalent 4c positions.
Apical oxygen and the half-occupied Sr and La retain their published
z coordinates on 4e sites.

The decoy keeps the same metric, nuclear group, species and occupations.
Only Fe moves from 2a at `(0,0,0)` to the distinct 2b orbit at
`(0,0,1/2)`. The second legitimate magnetic child in the desktop case
is the same deposited block with a new block name and the two propagation
rows reversed. The order and identities of all other rows are retained.

The HoNiO₃ pair is the CrysFML commensurate example from
`Testing/CIFs/CIFs-Examples/Commensurate`. It retains the P2₁/n parent
setting, the child axes `2a,b,2c`, and the BNS origin
`7/8,0,1/8` from the deposited child.

Independent Gemmi expansion of the nuclear and signed operations, with
coordinates folded into the parent by the two stated child bases,
recovers each occupied species and coordinate with its recorded
occupancy. There are 18 species-position rows in the LaSrFeO₄ parent
and 36 in its child, and 20 in the HoNiO₃ parent and 80 in its child.
La and Sr on the same position count as two half-occupied rows.
