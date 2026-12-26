# 0171. Auto fit

- **Status:** Accepted
- **Built:** yes
- **Date:** 2026-12-26
- **Decided by:** the owner where a rule says so, else the maintainers
- **Kind:** reference
- **Read when:** you change what Auto fit frees, in which order, what it keeps, holds or gives up, or how it ends
- **Theme:** fitting
- **Also under:** profiles and instruments
- **Binds:** `core/src/fit_sequence.cpp`, `core/include/edi/fit_sequence.hpp`
- **Check:** pending: the comparison of rule 19
- **Replaces:** the fitting rules of 0124 section 1

Auto fit is a short workflow of groups for a roughly right model. The five diagrams are part of the rule. The
[annex](annex/0171.md) gives reasons, sources, measurements and open points. χ² is the weighted sum of
squares, χ²ᵣ is χ² / (N − P).

## Rule

1. **Auto fit decides what the measured data can decide. What needs knowledge of the material, its physics or chemistry,
   stays with the user** (the owner). One function serves the app, Python and the
   assistant. It follows the experiment's diagram, then the last.
2. Ticked Free boxes are the user's choice: exactly those are fitted, and no effect is tried. All at once first. Then a
   second attempt from the start: the ticked scales alone, then all, with at most twice the iterations of the first. The
   lower end is kept. Ends more than 1 % apart are named. When both fail, the terms are fitted in groups; a failed
   group is asked again at the end.
3. The groups of all banks and datasets are fitted together. Independent ones are judged each.
4. With no box ticked, a loaded instrument file is not fitted. The zero offset is.
5. Wavelength, DIFC, DIFA, polarisation and the Kα ratio are fitted only when ticked. Without an instrument file rise
   and decay are fitted, and kept only when the fit is better.
6. A background the project has is the user's; more than one point for ten data points is held. A missing one is
   estimated, and fitted unless other boxes are ticked.
7. The cell of a phase is fitted once its scale is above 3 s.u. A phase whose scale goes below zero is held at 0 with its
   cell and atoms, named, and asked again at the end.
8. Ties: atoms on one site share one isotropic B. S/L and D/L are one value; two different ones stay, or with both
   ticked S/L is fitted. A magnetic-only phase has scale_mag = scale_nuc (V_nuc / V_mag)², from the phase of its
   parent space group. A user's tie stays.
9. **Tried effects.** Each is kept only when it passes its own test, with the s.u. of Bérar and Lelann.
   - extinction, single crystal: F = (χ²_without / χ²_with − 1) × reflections / terms is at least 4, the value above
     3 s.u. The report says "extinction or another loss at the strongest reflections";
   - roughness, X-rays: tried when a B is more than 3 plain s.u. below 0; kept when none is afterwards;
   - absorption, time of flight: in one bank at least 0.03 Å⁻¹ and above 3 s.u.
10. Occupancies, a missing atom or phase, sample displacement and transparency are only hints. X-rays: the 2θ zero is
    fitted, as edi has no cos θ shift for a flat plate.
11. Preferred orientation is a hint too: a senseless axis helps as much.
12. A weak term is held at 0 where 0 means "no effect"; if that costs too much, at its start value; else it is fitted. Too
    much is F = (χ²_held / χ²_free − 1) (N − P) / n above 4 for n held terms. A tensor is held or freed as a whole. At the
    end the held terms are asked once more. If any stays held, everything is fitted once from the start; that end is
    taken when it is more than 1 % lower. A Lorentzian term below zero is held at 0, an occupancy outside 0 to 1 at that
    limit, a coordinate without a usable s.u. where it was.
13. A negative B is judged once, at the end. Kept, it is shown in red and the run is not called good.
14. A width is judged only at reflections that reach a fitted point. So is a pseudo-Voigt mixing, at the end: outside 0 to
    1 by more than 0.25, its slope is held at 0, then the mixing at the limit, if F allows. Else the run is named not
    physical, and replaces an end with a right mixing only when that has more than twice its χ².
15. A group is kept when its fit finished and χ², never χ²ᵣ, did not rise. In a joint fit no dataset may end more than
    2 % above its own lowest kept χ², the start included.
16. When χ² ends more than 2 % above the start, and more than rule 12 allows, the project comes back unchanged, with the
    reason. Stop does the same; one Undo takes back a run.
17. The report names each held term, tried effect and refused lower end, with the reason.
18. Auto fit takes about ten plain fits at most, and never more than 60 fits. A group has at most 100 iterations.
19. Before a release every shipped single example is run with and without its boxes, beside the plain fit and the last
    version.

### Powder, neutrons, constant wavelength

```mermaid
flowchart TD
  S([Powder, neutrons, constant wavelength]) --> Z[Start: background estimated,<br/>widths from the instrument file or a measured peak]
  Z --> T{Boxes ticked<br/>by the user?}
  T -- "yes: exactly those" --> A
  T -- no --> Q{Is there a structure?}
  Q -- yes --> I1[Intensities from the structure.<br/>Scale calculated] --> P1
  Q -- no --> I2[Intensities free: Pawley] --> P1
  subgraph P["1 Profile"]
    P1{Instrument file<br/>loaded?}
    P1 -- yes --> P2[Cell, 2θ zero, background.<br/>The instrument stays] --> P5[Size and strain<br/>of the sample]
    P1 -- no --> P3[Cell, 2θ zero, background,<br/>U, V, W] --> P4[Lorentzian X, Y or mixing,<br/>asymmetry]
  end
  P5 --> N{Structure in<br/>the project?}
  P4 --> N
  N -- no --> X([Result: profile only])
  N -- yes --> R1
  subgraph R["2 Structure, profile fixed"]
    R1[Scale of each phase, background] --> R2[Coordinates, all atoms.<br/>If that fails: in halves,<br/>strongest scatterers first] --> R3[If already on:<br/>preferred orientation] --> R4[Displacements B, all atoms.<br/>If that fails: in halves,<br/>strongest scatterers first]
    R4 --> M{Magnetic?}
    M -- yes --> R5[Moments, all together]
  end
  M -- no --> A
  R5 --> A
  A[["3 Everything together, then the end of every run"]]
```

### Powder, X-rays

```mermaid
flowchart TD
  S([Powder, X-rays]) --> Z[Start: background estimated,<br/>widths from the instrument file or a measured peak.<br/>Fixed: wavelengths, Kα₂ ratio, polarisation]
  Z --> T{Boxes ticked<br/>by the user?}
  T -- "yes: exactly those" --> A
  T -- no --> Q{Is there a structure?}
  Q -- yes --> I1[Intensities from the structure.<br/>Scale calculated] --> P1
  Q -- no --> I2[Intensities free: Pawley] --> P1
  subgraph P["1 Profile"]
    P1{Instrument file<br/>loaded?}
    P1 -- yes --> P2[Cell, 2θ zero, background.<br/>The instrument stays] --> P5[Size and strain<br/>of the sample]
    P1 -- "no, Kα₁ and Kα₂" --> P3[Cell, 2θ zero, background,<br/>U, V, W] --> P4[Lorentzian X, Y or mixing,<br/>asymmetry]
    P1 -- "no, one wavelength" --> P3b[Cell, 2θ zero, background,<br/>Lorentzian X, Y] --> P4b[W, mixing, asymmetry.<br/>U and V if the project has them]
  end
  P5 --> N{Structure in<br/>the project?}
  P4 --> N
  P4b --> N
  N -- no --> X([Result: profile only])
  N -- yes --> R1
  subgraph R["2 Structure, profile fixed"]
    R1[Scale of each phase, background] --> R2[Coordinates, all atoms.<br/>If that fails: in halves,<br/>heavy atoms first] --> R3[If already on: surface roughness,<br/>preferred orientation] --> R4[Displacements B, all atoms.<br/>If that fails: in halves,<br/>heavy atoms first]
  end
  R4 --> A
  A[["3 Everything together, then the end of every run"]]
```

### Powder, neutrons, time of flight

```mermaid
flowchart TD
  S([Powder, neutrons, time of flight.<br/>All banks together]) --> Z[Start: background estimated.<br/>Fixed: DIFC, DIFA. Without an instrument file<br/>the result says that they are unchecked]
  Z --> T{Boxes ticked<br/>by the user?}
  T -- "yes: exactly those" --> A
  T -- no --> Q{Is there a structure?}
  Q -- yes --> I1[Intensities from the structure.<br/>Scale calculated] --> P1
  Q -- no --> I2[Intensities free: Pawley] --> P1
  subgraph P["1 Profile"]
    P1{Instrument file<br/>loaded?}
    P1 -- yes --> P6[Cell, time offset of each bank,<br/>background. The instrument stays] --> P2[Size and strain<br/>of the sample]
    P1 -- no --> P3[Cell, time offset of each bank,<br/>background, Gaussian width σ₁] --> P4[Widths σ₀, σ₂,<br/>Lorentzian γ] --> P5[Rise and decay of all banks,<br/>kept if the fit becomes better]
  end
  P2 --> N{Structure in<br/>the project?}
  P5 --> N
  N -- no --> X([Result: profile only])
  N -- yes --> R1
  subgraph R["2 Structure, profile fixed"]
    R1[Scale of each bank and phase, background] --> R2[Coordinates, all atoms.<br/>If that fails: in halves,<br/>strongest scatterers first] --> R3[If already on: absorption with the scale fixed,<br/>extinction] --> R4[Displacements B, all atoms.<br/>If that fails: in halves,<br/>strongest scatterers first]
    R4 --> M{Magnetic?}
    M -- yes --> R5[Moments, all together]
  end
  M -- no --> A
  R5 --> A
  A[["3 Everything together, then the end of every run"]]
```

### Single crystal

```mermaid
flowchart TD
  S([Single crystal,<br/>constant wavelength or time of flight]) --> T{Boxes ticked<br/>by the user?}
  T -- "yes: exactly those" --> A
  T -- no --> R1
  subgraph R["2 Structure"]
    R1[Scale] --> R2[Coordinates, all atoms.<br/>If that fails: in halves,<br/>strongest scatterers first] --> O{Extinction<br/>already on?}
    O -- yes --> R3[Extinction.<br/>A tensor is fitted or held as a whole] --> R4
    O -- no --> R4[Displacements, all atoms,<br/>as the project has them.<br/>If that fails: in halves,<br/>hydrogen last] --> M{Magnetic?}
    M -- yes --> R5[Moments, all together]
  end
  M -- no --> A
  R5 --> A
  A[["3 Everything together, then the end of every run"]]
```

### The end of every run

```mermaid
flowchart TD
  A([Everything together:<br/>profile and structure.<br/>With ticked boxes twice:<br/>all at once, and scales first, then all.<br/>The lower end stays]) --> F{Converged,<br/>χ² not higher?}
  F -- no --> G[Back to the last good state,<br/>with ticked boxes to the start.<br/>Give the groups back one by one,<br/>halve a group that fails] --> B
  F -- yes --> B{Boxes ticked<br/>by the user?}
  B -- yes --> C
  B -- no --> O["Try what is off, singly:<br/>extinction (single crystal),<br/>roughness (X-rays, B #lt; 0),<br/>absorption (time of flight).<br/>All good groups stay free"]
  O --> U{"Its own test passed?<br/>Extinction: F ≥ 4, > 3 s.u.<br/>Roughness: cures B #lt; 0<br/>TOF absorption: > 3 s.u.,<br/>at least 0.03 Å⁻¹"}
  U -- "yes: keep it" --> C
  U -- "no: off again" --> C
  C{Shape, strain, offset or effect below 2 s.u.,<br/>or two terms correlated above 0.99?} -- yes --> H[Hold it at 0 if 0 is physical;<br/>if that costs too much, at its start value.<br/>Of a pair only one.<br/>Never held: scale, cell, coordinates.<br/>Only if the fit stays as good: F ≤ 4.<br/>Still held after a second question: all fitted<br/>once from the start, the lower end stays] --> J
  C -- no --> J{A displacement B<br/>below zero?}
  J -- "within 2 s.u." --> K[Held at 0,<br/>if the fit stays as good] --> E
  J -- "clearly" --> W[Stays, in red, with a warning<br/>what to check] --> E
  J -- no --> E([Result: χ², what was held or tried and why.<br/>Correlations above 0.9 are named.<br/>Hints, not tried: preferred orientation, sample<br/>displacement, transparency, occupancies,<br/>a missing atom or phase])
```

## Why

The order is the common one of the literature.

| Rejected | Because |
|---|---|
| One term after another | 410 s against 5 s for a better plain fit |
| Everything at once | From poor starts it can end far off |
| Effects only as hints | The owner: try, turn off without real improvement |
