# 0078. Magnetic structures in edi

- **Status:** Accepted
- **Date:** 2026-11-03
- **Implementation:** 🟡 Partially implemented — the model, the `.edi` reading, the moment ties, the Structure page's
  categories and the viewer's arrows; pending: the dedicated Main groups, the Extra groups, the Analysis filter and the
  magCIF import from the app
- **Priority:** High

## Context

crysta describes a commensurate magnetic structure by its magnetic space group, its signed operators, the parent group
and propagation vectors, a moment per magnetic site and a magnetic form factor per atom type, and it calculates the
moments of every atom in the cell and the magnetic intensity of a neutron pattern. edi has to hold, show and draw these
without computing any of them itself.

## Decision

- **Core ownership.** A structure holds its moments as a keyed loop of rows (`atom_site_moment`, one per magnetic
  site, three parameters each), its form factors as another (`magnetic_form_factor`, one per declared type, three
  coefficients each) and the rest of the magnetic description as one value, held as written. crysta reads,
  checks, calculates and writes all of it: the ties a site's symmetry imposes on its moment, the moments in the cell
  and the magnetic intensity come from crysta through the adapter, never from edi code.
- **Structure page.** Main holds the magnetic space group, the propagation vectors and the moments; Extra holds the
  parent group and the form factors; the operators and the moments in the cell are on Info
  ([ADR-0118](0118-the-info-tab.md)). They appear as soon as the structure is
  Magnetic, before any site has an ion. A moment component the site symmetry fixes or ties is shown and not fittable, as a
  symmetry-fixed coordinate is. The moments table's ion choices follow the site's element: a new element drops a moment
  it has no magnetic ion for, and a form factor row for an element no site has goes. Add vector appends k = 0,0,0 for
  the user to edit. A change the structure cannot take (a k its cell cannot carry, a magnetic group or Setting crysta
  refuses) is not made: the field keeps its value and the reason shows in plain words in the app's error popup and the
  Messages center, never as a lasting label. Setting shows the dictionary default `a,b,c;0,0,0` when a file gives no
  transform.
- **Viewer.** The structure view draws each magnetic atom's moment as an arrow, from the moments in the cell crysta
  computed. The toolbar shows or hides them (`_structure_view.show_moments`, saved only when stated). Appearance sets
  the arrow length per Bohr magneton (1 Å by default) and where the arrow sits (`_structure_view.moment_view`:
  through the atom, from its centre or from its surface).
- **One view for the project** (it replaces the per-structure settings above). The `_structure_view` items (which atoms, bonds, polyhedra, moments
  shown, the moment scale, the arrow position and the appearance) are one set for the whole project, saved in `project.edi` and in no structure
  file, so switching structures keeps the view. The camera too is one for the project (owner record 0958fb450 item 7): rotation, zoom and pan stay
  when switching structures, so only the moments change; a different cell keeps the orientation and zoom and is centred the same way. The camera
  is not saved. A project saved before reads its first structure's items once as the project's; a scale a project saved keeps. The shaft has one
  thickness at every length; the head is the standard one (0.6 Å long, 0.3 Å wide) shortened to at most 35 % of the arrow and narrowed with it,
  never below 1.6 times the shaft, so a 1 μB arrow at the default scale keeps a visible shaft and a long arrow the standard head. The toolbar's
  Atoms choice draws every atom, the crystal's asymmetric unit (for a magnetic structure, its parent group's, as crysta decides), the magnetic
  one, the magnetic atoms or none; moments follow the drawn atoms, and with none stay at every magnetic site.
- **Moment forms.** The moments table shows a moment in crystal-axis, Cartesian or spherical form, with |M|, each
  derived value with its s.u. After a fit the s.u. come from the fit's covariance (correlations, and the cell where it
  was fitted, included); before one they are propagated as if the components were uncorrelated, and the tooltip says
  which. Without an s.u. every column shows five significant digits. A shown symmetry form names the first of its tied
  components (Mx,Mx,0); the saved one keeps the component the fit varies (My,My,0). An angle the moment does not fix
  shows a dash, with the reason in its tooltip. Every form takes its s.u.
  from crysta's one function: a free component whose fitted s.u. is undefined is never shown or used as 0, so any value
  that depends on it shows an undefined s.u., and a missing correlation withholds the s.u. it would need rather than
  falling back to uncorrelated propagation. A component no fitted parameter moves contributes nothing; a component
  tied by symmetry or set by a constraint takes its s.u. from the parameters it follows, whatever its free flag says.
  For a fit in spherical form, the modulus and angles belong to the same moment row as the
  crystal-axis components. The loader infers the fitted form from the values supplied in the
  row, so the file needs no separate form field. The moment controls translate edits in
  the displayed form to the row's stored inputs. The Parameters table edits those inputs
  directly. The crystal-axis parameters of a spherical row are derived and reject direct
  writes through the parameter API.
  An edit that changes the inputs to an admitted magnetic mode basis checks the completed candidate
  before writing values or relations. Cell, site and moment inputs include changes propagated from
  other structures or experiments. A new basis is checked on import, and Undo checks the state it
  would restore. The moment components have the physical range in [ADR-0010](0010-parameter-metadata-and-vocabulary.md).
  Fit and changes to the uncertainty rule also check that the affected basis reopens after the writer rounds its inputs.
  An explicit conversion to Crystal removes the magnetic basis. Save refuses a project that would lose a typed basis.
- **Form factors.** The moments table chooses each site's ion, shared by its atom type. The Magnetic form factors group
  on Extra has one row per magnetic atom type: the type and its ion, read only; the
  approximation, Spin only (⟨j₀⟩), Dipole (⟨j₀⟩ + C₂⟨j₂⟩) or Extended (⟨j₀⟩ + C₂⟨j₂⟩ + C₄⟨j₄⟩ + C₆⟨j₆⟩), whose words
  alone stand in the table (the owner, 2026-12-27); and the coefficients it uses,
  edited and fitted like any other parameter. A coefficient the approximation does not use, or whose term the ion's
  table lacks, is greyed out. C₂'s tooltip gives the Landé g it stands for, C₂ = 2/g − 1. The core holds a type's
  form factor as a keyed row (`magnetic_form_factor`) only once an edit or a file declares it; a row back at the
  defaults (its own ion, ⟨j₀⟩, every coefficient 0 and fixed) is removed, so the file says nothing it does not need.
- **Crystal or Magnetic.** The Structures table has a column after Type: Crystal or Magnetic, for an atom-based
  structure. Create makes Crystal, and a Crystal
  structure shows no magnetic group, the moments included. Switching to Magnetic sets the grey group of the current
  space group (Pnma → Pnma1′, BNS 62.442): every moment is zero by symmetry until a magnetic subgroup is chosen (CoSiO:
  Pnma, 62.441). Switching back to Crystal makes the crystal the atoms form (time reversal ignored, an
  anti-translation being a translation) and drops the moments after a confirmation. The cell stays when the tables hold
  that space group in it; otherwise the cell, sites and tensors go to the group's standard setting, and the linked
  experiments' phase scales, uniaxial size axes, Stephens terms and special reflections' indices go with them, so the
  atoms per volume and the pattern without moments stay the same. A free or started cell, site or tensor value, a
  texture and a size model that depends on other directions are not carried into new axes: the switch refuses, naming
  it. A magnetic CIF opens as Magnetic.
- **Magnetic space group** replaces Space group for a Magnetic structure, built like it: Number BNS and Name BNS as two
  linked, searchable fields (`_space_group_magn.number_BNS`, `.name_BNS`), and Setting as the transform to the BNS
  standard, `a,b,c;0,0,0` by default, in place of the IT code. It is read from either
  `_space_group_magn.transform_BNS_Pp_abc` or the `_space_group_magn_transforms` loop and written as the loop, as
  ISODISTORT writes it. Crystal system is shown read only and not saved (the dictionary has no item for it). On Extra,
  a separate read-only group shows the derived symbols, saved as the dictionary's `_space_group_magn` items: the UNI
  symbol, the OG number and name and the UNI point-group symbol. A Litvin point-group number supplied by a file is
  kept and written back unchanged; it is not derived. Extra shows only that supplied value, blank when absent.
  The parent space group is always present on Extra for a Magnetic structure, under its own heading
  (`_parent_space_group`); a file without one gets the magnetic group's
  own space group. Magnetic space group takes Space group's place, above Cell, in the sidebar and in the saved file's
  category order, and Propagation vectors follow it on Main: the vectors the file gives, else the one the magnetic group
  gives (k = 0 for a group in its parent's cell), never blank.
- **Site symmetry from the magnetic group.** For types I–III the family group (the operations
  with time reversal ignored) is the ordinary space group whose IT number is the BNS number's first part, in the
  setting the BNS transform gives. edi derives that table setting when it reads the structure and gives it to crysta
  as the structure's space group, so Wyckoff letters, multiplicities and coordinate ties come from the table and the
  cell and positions stay fittable. No `_space_group` is written for a Magnetic structure. A type
  IV group (its anti-translation makes the family a different lattice) and a setting the table does not hold keep the
  operators-only mode below.
  Legacy files that also declare `_space_group` follow the same family resolution when they give a BNS number;
  that older declaration must not select different tensor ties. Resolve the magnetic family before completing
  displacement tensors, including when a tensor row is missing. Without a BNS number, a matching declared family
  identifies the magnetic group before a save drops the declaration.
  For a Crystal structure, the loader infers an omitted Wyckoff letter or bare missing-value marker once from
  the cell and coordinates before completing the displacement tensors. It uses each supplied letter as written.
  A site without a letter in a text or a file somebody reads goes onto the special position its few digits mean, 0.33
  for 1/3, by crysta's `typed_position`, and the reader shows crysta's sentence about it. A project
  opened again does not move so, nor does a site with a letter, a free coordinate or one with an s.u.
  A site given at another image of its letter's position moves to the representative's image, with its s.u., free flags
  and tensor, and a rounded special coordinate takes its exact value. Every project import does the same. A relation on
  a coordinate that moved is refused, since it holds for the point as written.
  Bundled magnetic CLI inputs retain an explicit matching family declaration for compatibility with readers that
  do not infer the family from BNS metadata, including the independently loaded engine references. The canonical
  writer still omits it; both input forms must load with the same ties and intensities.
- **Files.** Each sidebar group maps to one magnetic CIF category, as the crystal groups map to theirs (COMCIFS
  magnetic CIF dictionary 1.1.0-dev). `_parent_space_group.derived`, which the dictionary does not define, is an edi
  extension: `true` marks a parent that is kept although it does not hold the child. It is saved only then. A file that
  gives such a parent without the mark, as edi saved it up to 26.20 or as a published CIF may, is read, the parent is
  kept and marked, and Messages says so. `false` states that the parent is declared, and then it must hold the child.
  A parent that cannot be read, or whose lattice does not hold the child's axes, is refused. The magnetic form factors
  keep the dictionary's `_atom_type_scat.neutron_magnetic_j0`…`_j6` coefficients where they apply, with the
  approximation and C₂ as edi's extension.
- **The parent on a group change.** Another magnetic group, setting or set of operators may not fit the declared parent
  space group. The change is allowed: the group's own parent takes its place in the same undoable step, and Messages
  names both. Operators given without a group name are first named from the magnetic table. Only a group with no parent
  in this cell removes it, and Messages gives the reason. A parent that still holds the new group stays. Without a
  recorded child transform the parent is tested in the structure's own cell, since the edit is made there. With one, the
  new parent is the space group of the new operators in the parent's cell, so the child transform and k stay as they
  are, also when no space group fits. The same operators in another order, or a lattice step away, are the same group
  and leave the parent alone. A file that is only read keeps its parent, as under Files.
- **Symmetry from the operators** (2026-11-08). When a structure's magnetic operators form no table setting (a type IV
  group, a setting the table does not hold), crysta decides it once and edi reads that decision: no position, cell or
  displacement ties, the cell and positions not fittable, no Wyckoff letter (the site table shows none, and the
  multiplicity is the operators' orbit), and an anisotropic site refused, with the reason, at load, at the type change
  and at the group selector, which then keeps the prior model. A type IV structure instead takes crysta's admitted
  site for each atom: its position, displacement and moment ties, its BNS Wyckoff letter (`.` when none applies) and
  the cell ties the group's metric allows, including when its spatial family matches a table setting. A table
  family moved by a BNS transform uses the metric in its written axes. Its BNS number and name stay while crysta
  verifies the operators against that entry. A setting change carries the entry through the new transform and
  the uniaxial size axis, Stephens terms and special reflections of the linked experiments into the new axes, and
  FullProf export and new atoms take their orbits from the operators.
- **One completion of an edit** (2026-11-27). Every magnetic edit (k, the group, a setting, and a coordinate, cell
  or displacement edit of a type IV structure) builds the structure as it would become and hands it to crysta's
  `complete_magnetic`. Only the completed result replaces the model; a refusal keeps the prior one.
- **The magnetic popup** (2026-11-26). Crystal → Magnetic on an atom-based Crystal structure opens a popup instead of
  setting the grey group; Cancel changes nothing. It takes a propagation vector (crysta's presets, k = 0 first, or
  three exact fractions), the magnetic sites (ticked by default where the element has a magnetic form factor), and
  whether to add non-zero starting moments. crysta finds the magnetic groups k allows off the GUI thread; the popup
  draws them as rows of maximal groups and their subgroups with the covering edges, each node with its BNS symbol and
  number, `#n` for a second embedding, its type, FM when a net moment is allowed, and the allowed moment components
  of each split site. The edges run from the bottom midpoint of the source card to the left midpoint of the child.
  Where rows wrap, the edge descends through the column gutter to keep the cards clear.
  Greyed nodes (groups without moments, unidentified classes) cannot be selected. **Add** makes
  one structure per selected group, named `<parent>_<BNS>` (a second embedding `_2`), and, as one undoable change,
  links each to every powder experiment linking the parent at scale S/N² (N parent cells), only the first enabled,
  keeps the parent's link disabled, and carries a March-Dollase texture row with its axis in the child's basis and the parent's isotropic size and strain
  terms, since the sample is the same one. Before
  publication, Add resolves the candidate's k rows against the live parent through the engine's exact selection
  and checks that the candidate has the resulting cell. A texture axis component above 1000, a child that cannot
  be built, or a link to a single-crystal experiment refuses the whole Add, naming the reason.
  Add reuses the graph's order parameters. The worker builds the children, checks magnetic intensities and validates
  their constraints on a project snapshot. The application checks that snapshot before publishing the batch. Cancelling an
  Add drops the pending request before it can publish.
- **Analysis from a loaded magnetic file.** The Structure Tools action reads a typed result with the Crystal row,
  ordered vectors and parent choices. It finds the Crystal row with the matching
  parent group, setting and transformed cell. It matches the symmetry-expanded atoms one to one in the child cell
  using the declared basis and origin, by species, occupancy and fractional position. The match accounts for
  crystallographic multiplicity and translations into a supercell. It uses Crysta's admitted site images, including
  separate type IV cosets at coincident positions. A primitive basis folds only aliases of a parent site related
  by a child lattice translation. If several Crystal rows match, the user can launch Magnetic from the intended
  row. Opening that chooser keeps the selected magnetic child's vector order. With no
  matching child selected, the chooser takes the matching files' vectors when they agree and the crystal has none of
  its own.
  A derived child keeps a snapshot of its Crystal parent with the group, setting, cell, site IDs, species,
  Wyckoff orbits and occupancies. Automatic discovery and confirmation use that snapshot through a fit and
  reopen. A site renamed in the parent is renamed in the snapshot too.
  The parent display, setting choices, crystal-site view and FullProf parent record use Crysta's resolved
  setting for both kinds of file, including an IT-only declaration. Where a group has two origin choices and the
  record names neither, the written transforms and the signed operations are compared with both: the one that fits is
  taken, choice 2 when both do, and the file saved afterwards names it. An older BNS transform that starts from origin
  choice 1 is read the same way. The empty vector table reports a missing parent
  when none is declared and uses the exact child transform when deciding whether to show Gamma. The recorded transform must agree with
  the declared transform. When several rows match, Tools
  offers a choice among them. An imported file without a parent snapshot uses the exact affine comparison
  of the occupied images and the metric.
- **ISO declarations on save.** Editing or fitting a mode family replaces its typed declarations.
  Other imported families keep their lexemes, including a zero mode count. Converting a typed family
  back to atom-based removes that family's declarations.
- **Magnetic analysis toolbar.** The first line holds the structure and sites, a read-only cell field for the
  selected vectors, and the arms selector and vector fields together with Remove and Add at the end. A single
  vector uses `k`. A set names its fields `k1`, `k2`, and so on. Every special-point field includes its star
  letter. The first field shows a committed custom vector while the graph is calculated and after a refusal.
  If the first field is being edited, all toolbar actions that search require Enter before submitting that vector.
  The second line holds the parameters and isotropy controls, then the levels, net moment and starting-moment controls,
  then the graph/list toggle. The parent grey group card shows two lines.
  The Symmetry modes table shows each mode's Fourier support in its k column, beside the site and amplitude.
- **Moments or symmetry modes** (the owner, 2026-12-10). The toolbar's `parameters: Moments | Symmetry modes`, first in
  its row because it alone changes which selectors follow it, chooses what describes each structure Add makes. Moments is
  the default: the structure is Atom-based with no mode family, and the third line of each card gives the allowed moment
  components of each site, for example `Co (0, 0, Mz)`, one site to a line in its tooltip. The list drops its Irrep column, since it has a column for each site. The isotropy filter, chosen
  order only and the primary irrep are hidden and have no effect. Symmetry modes shows them and adds Mode-based
  structures, as below. The groups offered and the sizes of the starting moments are the same for both, apart from
  chosen order only. Their directions are the same or ones the parent's symmetry makes equivalent, so the powder pattern
  is the same. The irreps are found when Symmetry modes is first chosen. If they cannot be computed, the dialog returns to
  Moments with the reason and that choice is disabled for this selection. The Modes column switches an added structure
  either way and keeps its moments. Saved projects keep the description they were saved with.
- **The irreps on the cards** (2026-11-30, the owner's direction of the same day). With Symmetry modes every card of
  the magnetic popup carries a third line: the irrep of the little group on the arm ±k and the order-parameter direction (`mΓ1⁺ (a)`)
  the group is the isotropy subgroup of, or, greyed, why it is none: the irreps it needs together (`needs mΓ5⁺ ⊕ mΓ7⁺`), the one it sits inside, or the missing arm by name (`only with k2`). A coupled order parameter puts each
  irrep beside its direction, for example `mR1⁺ (a;0) + mR2⁺ (0;b)`. The card's tooltip includes the full text.
  The toolbar's `isotropy: Any | Only` filter keeps every group or the isotropy subgroups with an order parameter, in the
  graph and the list, whose Irrep column always shows; the filter's tooltip carries the rule, and there is no note in
  the dialog. The lines stay the covering edges of the hovered or pinned card's lineage, as before; no line is drawn
  for its own sake. crysta computes the irreps and their isotropy subgroups in a second call after the subgroup graph,
  so a refusal there leaves the groups and Moments as they are. The dialog shows
  published ISO-IR labels with Greek letters and superscript signs and keeps the ASCII spelling (`mGM1+`) in files
  and comparisons. The app shows “Label unavailable” when the engine has no published label for the point.
- **Mode tables.** Each row represents one mode from the CIF loop. The label supplies the irrep and
  its order-parameter direction, the short mode name, k, and, for site modes, Site and WP. The family
  group names the type and shows the parent group once. The Irrep cell's tooltip shows the total
  amplitude for its irrep, direction and k. Editing or fitting a magnetic amplitude moves the
  moments through the basis, and the 3D view follows them. The magnetic dialog uses crysta's
  canonical basis. An imported ISODISTORT file keeps its own basis when crysta accepts it.
- **Partial magnetic mode selections.** Edi loads and saves `_edi_k_selection.admits` and the `_irrep` rows with
  the magnetic structure. Crysta uses those declarations to classify the family and adapt mixed columns
  (Crysta ADR-0143). Edi publishes the resulting amplitude parameters by mode ID. Held columns stay in the saved
  family at zero.
- **Mode-based structures.** A structure is Mode-based when at least one family is enabled. An Atom-based structure
  has editable atom sites and moments and shows no amplitude tables. For each enabled family,
  the parameters driven by its amplitudes are greyed as derived values. Other families keep their usual controls.
  The basis stays in the structure's `_iso_` text and each mode's amplitude is a parameter row (`iso_<type>mode`, by
  mode number). Structure and Analysis use the same parameter and popup, so both show and edit its Free state.
  Analysis names each amplitude as Irrep · Site · Mode, omitting Site for strain.
  When those parts repeat, the structure, family and mode number distinguish the names.
  Every calculation, fit and save takes the values the amplitudes give. The structure's coordinates,
  occupancies and cell follow them after an
  edit in the mode group and after a fit, with the family text rewritten to match, so the two never disagree when
  the file is read back. On Structure, mode tables use the same compact layout as Magnetic moments, with numeric
  values aligned at the right of their content-width columns. They show the mode label, the sites it moves where
  applicable, and its amplitude. On Main and in the Analysis category selector, mode groups follow
  the other structure groups in this order: magnetic, displacive, occupancy, strain and rotational.
  The Structures table's Modes cell opens the **Symmetry modes** popup, the one control for the displacive,
  occupancy, strain and magnetic families (the owner, 2026-12-09); applying it is a single undoable edit.
  The structure block stores its selection in
  `_edi_structure.mode_families` as a space-separated list in the order `displ occ strain mag`.
  An absent item takes the selection from the admitted mode loops in an older file. A bare dot
  selects no families. With any explicit list, unselected loops stay in the file and only the
  selected families supply amplitudes for calculation and fitting.
  Magnetic modes require a magnetic structure. Checking a distortion family uses the authored sites in
  the declared parent frame. With no parent record, the structure's group and identity transform give
  its zone-centre modes. Clearing a family saves its basis and signed coefficients in inactive
  ISO loops. The structure keeps a signature of the inputs to that basis in
  `_edi_structure.mode_reference`. With those inputs unchanged, reactivating the family restores
  the same basis, signed amplitudes and uncertainties across save and reopen. The popup and Text
  Apply use the same transition. Text and file readers consume the signature when that family is
  reactivated. Changing only a target's uncertainty updates the amplitude uncertainties through the
  held basis. The signed coefficients stay the same. A change to geometry or the admitted magnetic
  directions gives the family a new reference and a message explains the change. A declared dormant
  reference requires its family basis in the same file.
  A fixed cell, coordinate or occupancy uncertainty supplied in a companion item keeps its
  optional value through Text edits and saves, including when every family is off. A declared
  companion remains in the structure file when every entry is blank. Saving keeps an explicitly
  reported zero distinct from an omitted uncertainty.
  Magnetic conversion uses the zero-moment reference. The magnetic directions use the cell and
  positions given by the active strain and displacive families. Unchecking a family keeps the
  physical values its amplitudes gave. For magnetic modes, the current crystal-axis moment
  components become the per-atom inputs. Applying the whole selection is one
  edit. If any requested family has no modes or the decomposition is refused, the existing selection, basis
  and fit state stay in place.
  Changing a family's basis gives its new amplitudes their own parameter rows with the uncertainties propagated
  by the decomposition. The edit discards fit starts and relations for the replaced parameters and reports this
  in Messages. Other families retain their rows and fit history. Fit Undo restores only starts that still belong
  to the current description. Edit Undo restores the previous family set, basis and fit state together.
  Replacing a mode basis in Text clears that family's old fit starts and relations. When Text leaves an amplitude
  and its basis alone, Apply retains its live value and uncertainty at full precision, including when another
  project file is edited. Apply also retains the full precision of untouched cell, site and moment values when
  rebuilding a basis from the edited text. A magnetic matrix row names its moment component through the numbered deltamoment
  table. Changing that assignment changes the basis even when the matrix numbers stay the same.
  Making a magnetic structure a Crystal removes its magnetic amplitudes and the relations to them and to its
  removed moments and form factors. Distortion families and their fit state stay when the crystal setting has
  the same spatial operations. For a different crystal setting the Kind edit clears the incompatible families
  and their fit state after carrying their derived values into the sites and cell. The confirmation explains this
  before the change. Adding a grey group to a Crystal keeps its distortion basis and parent. Undo restores the
  previous Kind and data.
  A Mode-based structure also lists imported rotational rows with their held amplitudes.
  The engine adapter keeps the admitted magnetic basis at its original cell. A cell change carries the basis
  into the new cell using the same rule as the engine.
- **Find k from data.** Beside the k list, Find k from data offers each powder experiment linking the parent whose
  kept fit still matches its inputs (recorded when a fit is kept, compared again before a row is chosen; Calculate
  records nothing). It lists the peaks the fit leaves unexplained, ticked by default, and ranks propagation vectors
  for the ticked ones by crysta's search. Only a buildable row can be chosen; it sets k. A row that exceeds the
  engine's parent-cell limit, is underdetermined or incommensurate at this resolution says so.
  On the experiment pattern, **Find k** applies the last pending plot tap before taking its search snapshot.
  A double-click on the plot still resets the view. The search dialog shows how many candidates or set extensions
  it has examined. Closing the dialog, cancelling the search or changing the marks stops the worker and discards
  its unfinished results.
  Stopping marking keeps the table. The chart then shows only the peak whose row is selected, until the
  selection is cleared or the user leaves the group. The search uses the current experiment's one linked
  and enabled Crystal structure, ignoring linked Magnetic structures.
- **Find k at the command line.** `magnetic peaks` and `magnetic find-k` use the named powder
  bank. The forward calculation uses that bank and its linked phases, after applying any declared
  relations that supply their values. If the bank cannot calculate, measured peak marks still work
  and `peaks --unexplained` reports the reason it cannot show residual peaks. The peak indexes in
  `peaks --all` and `find-k --peak` come from the same list.
- **Picking a BNS group in place.** The Number BNS and Name BNS fields of a Magnetic structure take another group
  only within the structure's cell, its propagation vectors and its atoms (crysta's `admit_magnetic_space_group`);
  otherwise the refusal says to run the magnetic symmetry analysis again from the crystal structure it came from.
- **Identity.** The magnetic description and the moments are inputs of the structure's geometry and of every
  calculation it takes part in; a structure without them keeps its identity and its saved bytes.
  A PCR without a parent declaration keeps it absent. Edi preserves its propagation-vector
  rows in PCR comments. FullProf fits the exported magnetic cell with `Nvk = 0`.

## Consequences

- A magnetic structure loads, saves and calculates through the same paths as any other structure.
- The moments are fitted like any other parameter, with crysta's derivatives.

## Alternatives considered

| Alternative                                                | Verdict                                                                                                 |
| ---------------------------------------------------------- | ------------------------------------------------------------------------------------------------------- |
| Drawing moments from the site rows with edi's own symmetry | Rejected: edi computes no positions or symmetry images; crysta's moments in the cell are the one source |
| The arrow length saved in the project                      | Rejected: how the app looks is an app setting, not project data                                         |
