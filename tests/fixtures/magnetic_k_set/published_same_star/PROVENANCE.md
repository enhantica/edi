# Published same-star magnetic structures

The two files are unmodified MAGNDATA captures fetched on 2026-12-05.
Their signed operations, parent cell transforms, propagation vectors, order
rows, and magnetic moments supply the round-trip expectations.

| Entry | SHA-256 |
| --- | --- |
| [LaSrFeO₄](https://www.cryst.ehu.eus/magndata/index.php?index=2.42) | `d413b954e2915b6c614a3fd1daf9a4f931046bae4891704b3169fcde6e268c9c` |
| [USb](https://www.cryst.ehu.eus/magndata/index.php?index=3.12) | `cb630f1f6e8efd044ec7eb853e3b2b1331e72342d9280584ecb1757ec969ab74` |

## Crystal parent for the LaSrFeO₄ file-entry replay

`2.42_LaSrFeO4_parent.cif` is a separate nuclear model of the published
`I 4/m m m` parent. Its basal length is the deposited child value divided by
√2. The declared child basis `a+b,-a+b,c;0,0,0` maps fractional child
coordinates `(u,v,w)` to `(u-v,u+v,w)` in the parent. Under this map the
two equatorial oxygen rows belong to one tetragonal orbit. The axial oxygen,
Fe and the coincident half-occupied La and Sr sites retain their published
occupancies. The fixture has no magnetic metadata and was constructed from
the deposit without calling Edi or Crysta.
