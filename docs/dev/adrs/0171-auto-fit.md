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

Auto fit is a short workflow of groups for a roughly right model. The diagrams belong to the rule. The
[annex](annex/0171.md) has reasons, sources and measurements. χ² is the weighted sum of
squares, χ²ᵣ is χ² / (N − P).

## Rule

1. **Auto fit decides what the data can decide. What needs knowledge of the material, its physics or chemistry,
   stays with the user** (the owner). One function serves app, Python and assistant, by the
   experiment's diagram, then the last.
2. With Free boxes ticked exactly those are fitted, no effect is tried. First all at once, then again from the
   start: the ticked scales alone, then all, with at most twice the iterations. The lower end is kept. Ends over 1 %
   apart are named. When both fail, the terms go in groups; a failed group is asked again at the end.
3. All banks and datasets are fitted together, independent ones judged alone.
4. With nothing ticked, an instrument file is not fitted. A bank's 2θ or time offset is, however small: none is exactly
   0. Only the user, a missing s.u., correlation above 0.99 or an unfinished fit holds it; an unfinished fit's is tried
   once alone. A special reflection's shift is no offset: rule 12.
5. Wavelength, DIFC, DIFA, polarisation and the Kα ratio are fitted only when ticked. Without an instrument file rise
   and decay are fitted, and kept when better.
6. An existing background is the user's; more than one point for ten data points, or a point without data, is
   held. A missing one is estimated, and fitted unless boxes are ticked.
7. A phase's cell is fitted once its scale is above 3 s.u. One whose scale goes below zero is held at 0 with its
   cell and atoms, named, and asked again at the end. Of several phases, a fit of the scales and background first
   tells which the data show; the groups begin from its scales. Shown, it has its own click and Undo.
8. Ties: atoms on one site share one isotropic B. S/L and D/L are one value; two different ones stay, or with both
   ticked S/L is fitted. The scale of a magnetic-only phase follows a nuclear one above zero: scale_mag = scale_nuc
   (V_nuc / V_mag)², set once before the first fit. It is the only nuclear phase of the pattern with the parent space
   group the magnetic one names, or the only one there if it names none. Without such a phase there is no tie: the
   scale is fitted, or held when the moments are fitted. On a pattern with no nuclear phase it is fitted only when
   ticked with the moments held and not all 0. Magnetic peaks go with the scale times the moments squared. When all
   patterns that see a phase change its scale by the same factor k, its moments start at 1/√k of their value. The
   pattern then stays, unless the phase has an extinction in a dataset: that goes with the size of F. This needs that
   all moments that are not 0 are to be fitted, that no constraint of the user, on or off, names one, and that all
   stay within their limits. Of modes the amplitudes start so, of a moment in spherical form its modulus. Any other
   tie, and one with extinction, is checked before the first fit, with the moments as the tie leaves them: the scale
   follows if χ² after setting the tie is no more than 2 % higher in any dataset, else it stays. Compared is χ² of each
   dataset, calculated with all ties so far, with that of the project as opened, beside 10⁻⁹ per point for rounding.
   The last calculation of each pattern serves all ties, or a new one where it is not current, as a phase's curve goes
   with its scale. A phase with an extinction whose moments start at 1/√k is calculated alone for that pattern, with
   those moments, and so is one whose scale is 0. If the tie of a phase in several datasets fails,
   each dataset is asked by itself with the moments as they are, and the result names each that stays and why. The list
   of a shown run calculates no pattern: it says this before the click, and the box is clear either way. The scale on
   an X-ray pattern is not tied. User ties, on or off, go first: a scale or a moment such a constraint names, by any
   name of the parameter, is left to it. A magnetic scale neither tied nor fitted is named: the moments depend on it.
   With nothing else to fit, nothing is tied and nothing runs.
9. **Tried effects.** Each stays only if it passes its test, with the s.u. of Bérar and Lelann.
   - extinction, single crystal: F = (χ²_without / χ²_with − 1) × reflections / terms is at least 4, the value above
     3 s.u. Reported as "extinction or another loss at the strongest reflections";
   - roughness, X-rays: tried when a B is over 3 plain s.u. below 0; kept when none is afterwards;
   - absorption, time of flight: in one bank at least 0.03 Å⁻¹ and above 3 s.u.
10. Occupancies, a missing atom or phase, sample displacement and transparency are only hints. X-rays: the 2θ zero is
    fitted.
11. So is preferred orientation: a senseless axis helps as much.
12. A weak term, no offset, is held at 0 where 0 means "no effect"; if that costs too much, at its start value; else it
    is fitted. Too much is F = (χ²_held / χ²_free − 1) (N − P) / n above 4 for n held terms. A tensor is held or freed as
    a whole. At the end held terms are asked again. If any stays held, all is fitted once from the start, that end
    taken when over 1 % lower. A Lorentzian term below zero is held at 0, an occupancy outside 0 to 1 at that
    limit, a coordinate without usable s.u. where it was.
13. **Physical values at the end.** In the run a B may be negative; rule 9 can cure it. A B, Lorentzian term, scale,
    mixing or Gaussian width not physical after the last fit is held at its limit, mostly 0, whatever F says, and the
    rest fitted once more, until all are. The report gives the fitted value, both χ²ᵣ and what to look for. A hold
    leaving a width or mixing outside is undone. What stays outside, or a tensor not positive definite, is
    named: not physical.
14. A width is judged where reflections reach a fitted point. A mixing outside 0 to 1 or a squared Gaussian width below
    0 first touches its limit there, by its constant term. The terms that moved with it are then fixed, without an s.u.;
    all others keep those of the fit at the limit. A mixing over 0.25 outside replaces a physical end only below half
    its χ².
15. A group is kept when its fit finished and χ², not χ²ᵣ, did not rise. In a joint fit no dataset may end 2 % above
    its lowest kept χ², the start included. When zeros made a group worse, its other terms are asked at the end.
16. When χ² ends over 2 % above the start, and more than rules 12 and 13 explain, the project comes back unchanged,
    with why. So does Stop; one Undo reverts a run. The start is the project as opened, before the ties of rule 8. A
    background the project lacks is estimated before it, which the report says.
17. The report names each held term, tried effect and refused lower end, with reason, and where each dataset fits badly.
18. A run takes about ten plain fits, at most 60. A group takes no further fit after 100 iterations; a fit that starts
    twice for small moments counts both runs, so it can pass them, and a converged end stands.
19. Before a release every single example runs with and without boxes, beside plain fit and last version.

### Powder, neutrons, constant wavelength

```mermaid
flowchart TD
  S([Powder, neutrons, constant wavelength]) --> Z[Start: background estimated,<br/>widths from the instrument file or a measured peak]
  Z --> T{Boxes ticked?}
  T -- "yes: exactly those" --> A
  T -- no --> Q{Is there a structure?}
  Q -- yes --> I1[Intensities from the structure.<br/>Scale calculated] --> P1
  Q -- no --> I2[Intensities free: Pawley] --> P1
  subgraph P["1 Profile"]
    P1{Instrument file<br/>loaded?}
    P1 -- yes --> P2[Cell, 2θ zero, background.<br/>The instrument stays] --> P5[Size and strain]
    P1 -- no --> P3[Cell, 2θ zero, background,<br/>U, V, W] --> P4[Lorentzian X, Y or mixing,<br/>asymmetry]
  end
  P5 --> N{Structure in<br/>the project?}
  P4 --> N
  N -- no --> X([Result: profile only])
  N -- yes --> R1
  subgraph R["2 Structure, profile fixed"]
    R1[Scale of each phase, background] --> R2[Coordinates, all atoms.<br/>On failure in halves,<br/>strongest scatterers first] --> R3[If already on:<br/>preferred orientation] --> R4[Displacements B, all atoms.<br/>If not, in halves,<br/>strongest scatterers first]
    R4 --> M{Magnetic?}
    M -- yes --> R5[All moments]
  end
  M -- no --> A
  R5 --> A
  A[["3 Everything together, then the end of every run"]]
```

### Powder, X-rays

```mermaid
flowchart TD
  S([Powder, X-rays]) --> Z[Start: background estimated,<br/>widths from the instrument file or a measured peak.<br/>Fixed: wavelengths, Kα₂ ratio, polarisation]
  Z --> T{Boxes ticked?}
  T -- "yes: exactly those" --> A
  T -- no --> Q{Is there a structure?}
  Q -- yes --> I1[Intensities from the structure.<br/>Scale calculated] --> P1
  Q -- no --> I2[Intensities free: Pawley] --> P1
  subgraph P["1 Profile"]
    P1{Instrument file<br/>loaded?}
    P1 -- yes --> P2[Cell, 2θ zero, background.<br/>The instrument stays] --> P5[Size and strain]
    P1 -- "no, Kα₁ and Kα₂" --> P3[Cell, 2θ zero, background,<br/>U, V, W] --> P4[Lorentzian X, Y or mixing,<br/>asymmetry]
    P1 -- "no, one wavelength" --> P3b[Cell, 2θ zero, background,<br/>Lorentzian X, Y] --> P4b[W, mixing, asymmetry.<br/>U and V if the project has them]
  end
  P5 --> N{Structure in<br/>the project?}
  P4 --> N
  P4b --> N
  N -- no --> X([Result: profile only])
  N -- yes --> R1
  subgraph R["2 Structure, profile fixed"]
    R1[Scale of each phase, background] --> R2[Coordinates, all atoms.<br/>On failure in halves,<br/>heavy atoms first] --> R3[If already on: surface roughness,<br/>preferred orientation] --> R4[Displacements B, all atoms.<br/>If not, in halves,<br/>heavy atoms first]
  end
  R4 --> A
  A[["3 Everything together, then the end of every run"]]
```

### Powder, neutrons, time of flight

```mermaid
flowchart TD
  S([Powder, neutrons, time of flight.<br/>All banks together]) --> Z[Start: background estimated.<br/>Fixed: DIFC, DIFA. Without an instrument file<br/>the result says that they are unchecked]
  Z --> T{Boxes ticked?}
  T -- "yes: exactly those" --> A
  T -- no --> Q{Is there a structure?}
  Q -- yes --> I1[Intensities from the structure.<br/>Scale calculated] --> P1
  Q -- no --> I2[Intensities free: Pawley] --> P1
  subgraph P["1 Profile"]
    P1{Instrument file<br/>loaded?}
    P1 -- yes --> P6[Cell, time offset of each bank,<br/>background. The instrument stays] --> P2[Size and strain]
    P1 -- no --> P3[Cell, time offset of each bank,<br/>background, Gaussian width σ₁] --> P4[Widths σ₀, σ₂,<br/>Lorentzian γ] --> P5[Rise and decay of all banks,<br/>kept if the fit becomes better]
  end
  P2 --> N{Structure in<br/>the project?}
  P5 --> N
  N -- no --> X([Result: profile only])
  N -- yes --> R1
  subgraph R["2 Structure, profile fixed"]
    R1[Scale of each bank and phase, background] --> R2[Coordinates, all atoms.<br/>On failure in halves,<br/>strongest scatterers first] --> R3[If already on: absorption with the scale fixed,<br/>extinction] --> R4[Displacements B, all atoms.<br/>If not, in halves,<br/>strongest scatterers first]
    R4 --> M{Magnetic?}
    M -- yes --> R5[All moments]
  end
  M -- no --> A
  R5 --> A
  A[["3 Everything together, then the end of every run"]]
```

### Single crystal

```mermaid
flowchart TD
  S([Single crystal,<br/>constant wavelength or time of flight]) --> T{Boxes ticked?}
  T -- "yes: exactly those" --> A
  T -- no --> R1
  subgraph R["2 Structure"]
    R1[Scale] --> R2[Coordinates, all atoms.<br/>On failure in halves,<br/>strongest scatterers first] --> O{Extinction<br/>already on?}
    O -- yes --> R3[Extinction.<br/>A tensor is fitted or held as a whole] --> R4
    O -- no --> R4[Displacements, all atoms,<br/>as the project has them.<br/>On failure in halves,<br/>hydrogen last] --> M{Magnetic?}
    M -- yes --> R5[All moments]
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
  F -- yes --> B{Boxes ticked?}
  B -- yes --> C
  B -- no --> O["Try what is off, singly:<br/>extinction (single crystal),<br/>roughness (X-rays, B #lt; 0),<br/>absorption (time of flight).<br/>All good groups stay free"]
  O --> U{"Its own test passed?<br/>Extinction: F ≥ 4, > 3 s.u.<br/>Roughness: cures B #lt; 0<br/>TOF absorption: > 3 s.u.,<br/>at least 0.03 Å⁻¹"}
  U -- "yes: keep it" --> C
  U -- "no: off again" --> C
  C{Shape, strain or effect below 2 s.u.,<br/>or two terms correlated above 0.99?} -- yes --> H[Hold it at 0 if 0 is physical;<br/>if that costs too much, at its start value.<br/>Offsets: at the start value.<br/>Of a pair only one.<br/>Never held here: scale, cell, coordinates.<br/>Only if the fit stays as good: F ≤ 4.<br/>Still held after a second question: all fitted<br/>once from the start, the lower end stays] --> J
  C -- no --> J{Is a value still not physical?<br/>B, Lorentzian term, width<br/>or scale below 0,<br/>mixing outside 0 to 1}
  J -- yes --> K[Held at its limit, mostly 0,<br/>whatever it costs in χ².<br/>Everything else is fitted once more.<br/>Named in the report, also where<br/>no such fit is possible] --> J
  J -- no --> E([Result: χ², what was held or tried and why.<br/>Correlations above 0.9 are named.<br/>Hints, not tried: preferred orientation, sample<br/>displacement, transparency, occupancies,<br/>a missing atom or phase])
```

## Why

| Rejected | Because |
|---|---|
| One term after another | 410 s against 5 s for a better plain fit |
| Everything at once | From poor starts it can end far off |
| Effects only as hints | The owner: try, turn off without real improvement |
