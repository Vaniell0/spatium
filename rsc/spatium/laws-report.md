# Laws of the spaces

Written by `rsc_laws discover`; checked by ctest (`rsc_laws_<space>`, `rsc_laws hold`). Terms up to size 7 over log, exp, the metric and the distance, 788 kept and 348 merged, on 25 spaces of the connectivity matrix, 732 inputs each.

574 laws in 23 classes. A class is the set of spaces a law holds on; it is set against the library's concepts on the spaces that are nodes of graph.json (E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, SPD2-logE, SPD2-affine, Sphere-implicit, Sphere-implicit-typed, SPD2-affinexS2).

| spaces | laws | the library's concept on those spaces | shortest law |
|---|---|---|---|
| every space | 213 | -- | `0 <= g_p(u,u)` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, SPD2-affine, Torus-typed, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, S2xS2, SPD2-affinexS2, CylinderxE3 | 280 | Distanced | `0 <= d(p,q)` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, SPD2-affine, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, S2xS2, SPD2-affinexS2, CylinderxE3 | 5 | Distanced | `d(p,exp(p,u)) <= d(p,exp(p,-u))` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, SPD2-affine, Torus-typed, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, SPD2-affinexS2, CylinderxE3 | 4 | Distanced | `(u+-u) = log(p,exp(q,log(q,p)))` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, SPD2-affine, Torus-typed, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, S2xS2, CylinderxE3 | 4 | -- | `0 = 2*d(r,r)` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, Torus-typed, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, S2xS2, SPD2-affinexS2, CylinderxE3 | 2 | -- | `d(q,exp(p,2u)) <= d(exp(p,2u),q)` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, SPD2-affine, Torus-typed, Sphere-implicit-typed, H2-derived, Cylinder-ADL, S2xH2, H2xE3, S2xS2, SPD2-affinexS2, CylinderxE3 | 2 | Distanced | `d(p,q) <= (d(p,r)+d(q,r))` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, SPD2-logE, SPD2-affine, Torus-typed, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, SPD2-affinexS2, CylinderxE3 | 4 | Distanced | `0 = 1/2*d(q,q)` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, SPD2-affine, Sphere-implicit-typed, S2-derived, Cylinder-ADL, S2xH2, H2xE3, S2xS2, SPD2-affinexS2, CylinderxE3 | 3 | Distanced | `d(p,exp(p,u)) = d(p,exp(p,-u))` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, SPD2-affine, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, SPD2-affinexS2, CylinderxE3 | 2 | Distanced | `d(exp(p,w/2),p) <= 2*d(p,exp(p,w))` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, SPD2-affine, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, S2xS2, CylinderxE3 | 2 | -- | `d(exp(p,2u),p) <= 2*d(p,exp(p,u))` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, S2xE1, SPD2-logE, SPD2-affine, Torus-typed, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, CylinderxE3 | 2 | -- | `d(q,r) = (d(q,q)+d(q,r))` |
| E1, E3, E4, S1, S2, S3, S7, H1, H2, H4, SPD2-logE, SPD2-affine, Torus-typed, Sphere-implicit-typed, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, CylinderxE3 | 2 | -- | `0 = 2*d(q,q)` |
| E1, E3, E4, H1, H2, H4, SPD2-logE, SPD2-affine, S2-derived, H2-derived, Cylinder-ADL, S2xH2, H2xE3, SPD2-affinexS2, CylinderxE3 | 2 | -- | `d(exp(p,w/2),p) <= d(p,exp(p,w))` |
| E1, E3, E4, H1, H2, H4, SPD2-logE, SPD2-affine, Torus-typed, S2-derived, H2-derived, S2xH2, H2xE3, SPD2-affinexS2, CylinderxE3 | 2 | -- | `1/2*d(p,exp(p,u)) <= d(p,exp(p,2u))` |
| E1, E3, E4, H1, H2, H4, SPD2-logE, SPD2-affine, S2-derived, H2-derived, S2xH2, H2xE3, SPD2-affinexS2, CylinderxE3 | 5 | -- | `d(p,exp(p,u/2)) <= d(p,exp(p,u))` |
| E1, E3, E4, H1, H2, H4, SPD2-logE, SPD2-affine, S2-derived, H2-derived, Cylinder-ADL, H2xE3, CylinderxE3 | 3 | -- | `u = 2log(p,exp(p,u/2))` |
| E1, E3, E4, H1, H2, H4, SPD2-logE, SPD2-affine, Torus-typed, S2-derived, H2-derived, H2xE3 | 4 | -- | `d(p,exp(p,w)) <= d(p,exp(p,2w))` |
| E1, E3, E4, H1, H2, H4, SPD2-logE, SPD2-affine, S2-derived, H2-derived, H2xE3 | 11 | -- | `w = log(p,exp(p,w))` |
| E1, E3, E4, H1, H2, H4, SPD2-logE, SPD2-affine, S2-derived, H2xE3 | 12 | -- | `u = log(p,exp(p,u))` |
| E1, E3, E4, H1, H2, H4, SPD2-logE, S2-derived, H2-derived, H2xE3 | 1 | -- | `d(exp(p,2u),p) = 2*d(p,exp(p,u))` |
| E1, E3, E4, H1, H2, H4, SPD2-logE, S2-derived, H2xE3 | 5 | -- | `u = log(p,exp(p,2u))/2` |
| S7 | 4 | -- | `g_p(u,-(u+w)) <= g_p(w,2(u+w))` |

## Tasks (7 open, 2 triaged)

- H2-derived: breaks a law of its neighbours (3 laws): `d(p,exp(p,u)) = d(p,exp(p,-u))`
- S2-derived: breaks a law of its neighbours (2 laws): `d(p,q) <= (d(p,r)+d(q,r))`
- S2xE1: breaks a law of its neighbours (6 laws): `0 = 1/2*d(q,q)`
- S2xS2: breaks a law of its neighbours (14 laws): `0 = 1/2*d(q,q)`
- SPD2-affine: breaks a law of its neighbours (2 laws): `d(q,exp(p,2u)) <= d(exp(p,2u),q)`
- SPD2-affinexS2: breaks a law of its neighbours (10 laws): `0 = 2*d(q,q)`
- Torus-typed: breaks a law of its neighbours (12 laws): `d(p,exp(p,u)) = d(p,exp(p,-u))`

Triaged, no defect:

- Sphere-implicit: `p = exp(q,log(q,p))` -- an erased level set: its log is a retraction, the chord projected on the tangent plane, and the library withholds its distance for that reason (core/access.hpp)
- Torus-chart: `p = exp(q,log(q,p))` -- an erased chart: its exp is project(p + v t), a retraction, so exp after log is not the identity
