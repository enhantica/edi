# 0129. Instrument resolution and sample broadening

- **Status:** Accepted
- **Date:** 2026-12-05
- **Implementation:** ✅ Implemented — the model, its `.edi` items, the roles, the adapter, the instrument file
  formats, Python, the command line and the app, which shows one Peak profile group and not the two of decision 6
  ([ADR-0129 (size and strain)](0129-crystallite-size-and-strain-per-phase.md) point 6)
- **Priority:** High
- **Forward constraint (binding on new features):** a peak width enters an experiment either as instrument resolution
  or as sample broadening, never as a sum of both. A new instrument format reads into the instrument items, the
  resolution table and the correction; a new sample model enters through the sample rows. Whether an item is
  instrument or sample is crysta's dictionary `role`, never a list in edi.

Amends [ADR-0096](0096-fullprof-project-import.md) and [ADR-0097](0097-gsas-ii-project-import.md). Reverses the
"IRF split" row of [ADR-0098](0098-project-import-from-other-programs.md).

## Context

An experiment's peak widths come from two causes: the instrument, measured once on a standard, and the sample, refined
for each sample. FullProf, GSAS-II and MAUD keep them apart (an IRF or a parameter file beside the sample's terms);
edi kept one set of widths. Its FullProf import added an IRF's terms into the pcr's and kept only the sums
(ADR-0096), its GSAS-II import added the size and microstrain into the widths (ADR-0097), and ADR-0098 rejected
keeping the split. That was reversed on 2026-12-04: crysta now composes the two parts in one place
(Gaussian squares add, Lorentzian widths add), gives each dictionary row a `role`, and adds width laws,
resolution tables, the instrument file record, corrections and the TOF crossover law.

## Decision

1. **Two parts.** An experiment's broadening is its instrument resolution plus its sample broadening. The instrument
   resolution is the `role: instrument` items of `_peak` and `_instrument`, the width laws (`_instrument_profile.broad_gauss_law`,
   `_instrument_profile.broad_lorentz_law`), a resolution table (`_instrument_profile.kind table` and the `_instrument_profile_table` loop), the TOF
   calibration law and its crossover items, `_instrument_file` with its `_instrument_file_item` loop, and the
   `_peak_correction` and `_instrument_correction` corrections. The sample broadening is the `role: sample` items and
   the per-phase rows of [ADR-0129 (size and strain)](0129-crystallite-size-and-strain-per-phase.md). Item names, units and tokens are crysta's dictionary rows.
2. **Role.** `ParameterSpec` carries the dictionary's `role` (`instrument`, `sample` or none), read from crysta's
   dictionary, so one vocabulary decides what an instrument file holds and which sidebar group
   shows an item.
3. **Instrument file.** `_instrument_file` records the file a resolution came from (name, format, bank, note) and
   `_instrument_file_item` lists the items it supplied, with the values it gave. The values are ordinary parameters:
   loading fixes them, and they are then edited and freed as any other. The file's name stays recorded whatever is
   changed later, with no mark on a changed value.
   **Amended 2026-12-10:** there is no instrument lock. `_instrument_file.locked` from an older project is read and
   ignored, and its items without a file name are dropped, so the project opens editable.
   **Amended 2026-12-24:** the lock on the peak function goes too, as the owner's decision of 2026-12-10 meant. The app's
   Function selector stays usable beside a file or a table. A message names the file's items the new function does not
   use; the file and its record keep them, and Undo brings them back. A function the pattern cannot be calculated with
   is taken back with its reason, as any such change. A table stays and gives the widths. Python, which
   has no Undo, and the Text tab still refuse another function for a calibrated experiment.
   **Amended by ADR-0149:** a line shift or X-ray term the record lists keeps its line at zero, and a file without
   the line takes the listed value, with a message.
4. **No folding.** A file's part is kept as the file gave it, on its own law or table. A project-local change to the
   instrument is a correction, added by crysta as FullProf adds pcr and IRF values, and exists only beside a file.
5. **Adapter.** The adapter passes the instrument items, the laws, the table, the corrections, the crossover items
   and the instrument file record to crysta as they are, and the sample terms separately; it never adds one to
   another. A pure CW profile carries only its own Gaussian or Lorentzian sample pair.
6. **App.** The experiment sidebar shows two groups, "Peak profile · Instrument" (the profile selector and the
   resolution terms; the group an instrument file fills) and "Peak profile ·
   Sample" (the per-phase models of ADR-0129, size and strain). The instrument group is a six-column grid with one row
   per component family: CW U V W X Y Z (X, Y and Z are instrument terms, filled from a file and fitted on a
   standard), the asymmetry, the free mixing; TOF σ, γ, then α β, then the crossover terms. A table kind shows its
   table and no law fields. The TCH X and Y of a file below schema 5 stay widths and move to the phases
   only when the file states separate widths (ADR-0143). Both groups lay out as the other sidebar groups do (ADR-0017): the same
   selector rows, field grid, captions and states, and no extra notes.
   The Experiments table's **Instrument file** cell and its menu follow one state table for every row. The cell
   shows the loaded file's name, or Load ▾, as the Datasets cell of an experiment without data does. The menu has the same
   items in every row, under the heading Instrument file: a load line for each program edi reads (ADR-0017 §4) and
   Save instrument file as….

   | Row's instrument | Cell | Load lines | Save instrument file as… |
   | --- | --- | --- | --- |
   | loaded from a file | the file's name ▾ | enabled | enabled |
   | any other powder instrument: a new experiment's, or fitted or edited in the project | Load ▾ | enabled | enabled |
   | no instrument resolution (single crystal) | empty, no menu | none | none |
   | a scan's rows | no Instrument file column | none | none |

   The banks of an experiment or a series, and files of several banks, follow
   [ADR-0135](0135-instrument-files-per-bank.md).

   The load lines are enabled whenever the core allows a file (`can_load_instrument_file`: a powder Bragg
   experiment). A file loaded over an instrument replaces it, whether it came from another file or a fit, and keeps
   the measured data, for example to start a new calibration from last month's file. A load that would
   remove a term an enabled constraint or a Shared group still uses, or give an experiment a resolution that does not
   use a term of a Shared group in effect (a table for the law's widths), is refused, naming them, and changes nothing:
   the file is first loaded into a copy of the project, checked by crysta's relation check and the Shared check. "Save instrument file as…" is
   enabled whenever the row holds an instrument resolution.
7. **Instrument sources.** Use a load line to set up a new experiment, before or after loading its
   observations, or to replace an experiment's instrument.
   The supported sources are other programs' files, edi's own `.edi` and a CIF with an instrument block, of which edi takes only the instrument part
   (its beam mode and probe must match; the peak type, laws, `role: instrument` items, table and calibration law),
   recorded as in item 3. Every instrument file states the whole resolution and every format takes one path.
   Reading a bank works out, once, its **profile**: the
   instrument part loading it sets (peak type, laws, kind, calibration law, every instrument item and slot, the
   table), the items it leaves the experiment's own, and the items its record lists. The profile is checked as a
   project's reader checks an experiment, with the same function its load runs (`check_instrument_readable`: the line
   shifts' sum finite; under the crossover law the polynomial quadratic and rates are 0 and fixed). The SDK's
   table rule also applies when a whole experiment enters the project, when it is calculated or fitted, and
   when it is saved or exported. CW Gaussian FWHM is positive. TOF Gaussian variance and Lorentzian FWHM can
   be zero. Loading applies the checked profile to the experiment and preserves its other settings.
   Each instrument field has one role in the profile:
   - **Offset**: the 2θ, d→TOF and thermal zeros and the CW line shifts, where the sample sits in the beam. One the
     file states is taken, its free state the experiment's; one it does not (absent, `?` or `.`) stays
     the experiment's own, each shift on its own, so what the result holds is checked whole before it is taken.
     A FullProf `.irf` export leaves the sample displacement and transparency out, as FullProf keeps them with the
     sample (its `.pcr`): a standard fitted with them exports its resolution, and each sample fits its own. A GSAS-II
     `.instprm` export still refuses an experiment that has either, naming it.
   - **Setup**: the X-ray polarization and monochromator angle. One the file states is taken and fixed; one it does
     not stays the experiment's own, since a FullProf `.irf` has no place for them and its `.pcr` does.
   - **Resolution**: everything else. A stated term is taken and fixed. A term the file leaves unknown (`?`, or a
     tag its reader had to fill in) stays the experiment's own value and leaves the fit. Any other is the file's own
     value, out of the fit: 0 for the epithermal reciprocal (never drawn), under the crossover law for the polynomial
     quadratic and rates, and for the second wavelength's ratio of a file stating one line.
     A profile without a wavelength retains the receiver's pair. An X-ray bank with no second line
     has the native reader's zero pair.
   Every reader decodes a value the same way (`instrument_text::decode`), with the quote bit the source gave it: a
   number, signed or not, its standard uncertainty in brackets dropped; absent (nothing there); or unknown (an
   unquoted `?` or `.`). A quoted `'?'` is text, and empty brackets, which mark a refined value in edi's own files, are
   no foreign spelling: both are refused as numbers. Only a number states a value: an absent or unknown one is never
   read as 0, and a value the reader would otherwise fill in (a GSAS-II polarization the file does not give, a
   monochromator angle no GSAS file holds, a blank ICONS zero) is not stated, so the experiment keeps its own. A term
   a reader holds at the model's zero because the file does not reach it (a GSAS-II Z or difA left out, the reciprocal
   and α₀ GSAS has no place for, the Caglioti and mixing terms past a MAUD loop's end) is written but never counted as
   supplied, so the record tells it from a file value.
   A term the profile cannot hold (a nonzero Res=6 reciprocal) is carried to the check and refused, never zeroed.
   Every reader of CIF text, MAUD's included, reads it with edi's one CIF lexer, the project reader's own
   (`cif_lexer::tokenize`), refusing what it refuses (an unterminated quoted string, text field or list), a line
   ending in LF, CRLF or a lone CR as CIF 1.1 allows, names and the words `data_` and `loop_` in any case, and a CIF
   2.0 triple-quoted string, list or table as one value, read by the CIF2 grammar (values apart by white space, a
   table's entries a quoted key, a colon and a value, a bare value holding a quote after its first character, a
   text field whole, each bracket closing with its partner; anything else refused), and the CIF 2.0 heading found
   after an optional byte-order mark by every pass. An instrument source in CIF 2.0 is read by the whole CIF2
   grammar: a quoted string ends at its own delimiter and white space follows it, and a bare value holds no bracket
   and is no name, frame reference or reserved word. A project keeps the lenient reading its writer relies on. Each format has one reader that
   frames its records and types every field before anything else looks at the file; bank discovery and each bank's
   experiment read only that typed record. A CIF is framed into blocks of items and loops (each item with a value,
   each loop naming columns and filling whole rows, no value without a name, a non-empty block code), and a framing
   error inside a block refuses that block's bank. A save frame's items are the frame's, never the bank's: the
   frames are set aside after their own framing is checked (closed, inside a block, never nested, as CIF 2.0 §4(a)
   has it, each name and frame code once). Block codes, frame codes and names compare by Unicode canonical caseless
   matching (`unicode_text::caseless`, tables from Python's `unicodedata`), so `data_Å` and `data_å` are one code,
   and a name whose canonical form is ASCII is that name to every reader of the block, MAUD's included (`_peaK.type` with a Kelvin
   sign is `_peak_profile.function`).
   An item the dictionary types as a number is an unquoted number, `?` or `.`: a quoted value is text in CIF, so
   `'0.01'` is refused, and so is a single-valued item written as a loop column. The experiment reader is given text
   made from the typed blocks alone, each kept token at its own place. White space follows a text field's closing
   `;`. Each format reads every number by one grammar, from the reader it is written for, and refuses anything the
   grammar does not parse (`instrument_text::scan_number`): CIF's numeric value for CIF, pdCIF and MAUD (a standard
   uncertainty in brackets); a Fortran real for FullProf, every numeric record split as a list-directed read splits
   it (blanks or a comma, `r*c` repeats, a slash ends the list, a null value refused). PCR, IRF and INT numbers
   share the signed decimal grammar with optional exponents. `E` and `D` are case-insensitive, and a signed exponent
   can omit the letter. Python's `float` and `int` for GSAS-II's INSTPRM and GSAS
   PRM (any script's decimal digits and Unicode white space at the ends, an underscore between digits, no quotes,
   uncertainty or empty value). An exponent may have any number of digits: a zero significand is zero, a value
   below a double's range is zero, and one above it is refused. After grammar validation, the readers use Crysta's
   locale-independent decimal conversion, which preserves subnormals on the supported macOS versions. Integer
   fields take the sign and digits alone. An INSTPRM section is typed before its bank is built: every item its
   Type reads, every numeric item a number whether
   or not the profile uses it (`Gonio.radius`, `fltPath`, `Azimuth`), `Source`, `Diff-type` and `InstrName` free
   text. A FullProf bank gives each labelled record once, and its END stands alone;
   `D2TOF` and `ZD2TOF` are one calibration. A width row may carry CrysFML's keyword on any line, the first
   included: `UVWXYZ` (or `UVWXYZ1`) is both wavelengths' law, `UVWXYZ2` the second's, read only beside an equal
   first law. A keyed row is in CrysFML's basis, its 2θ polynomials in 2θ/100, and is rescaled to edi's degrees;
   `IRFTYPE` names its law (`TCH_pV_IRF1` to `3`, the laws of Res=1 to 3; none is `TCH_pV_IRF1`), which decides an
   unstated Res and must be a stated one. CrysFML's `N_POINTS` table is a Res=4 table of the size it states (FullProf's
   60-point limit binds its bare table only), its rows read only with no shift and a unit intensity factor, and the
   `IRFTYPE` CrysFML writes before it names no law the table uses. A TOF look-up table is typed with its axis: FullProf's lists
   d (Å), CrysFML's time of flight (µs). Two records declare the axis: CrysFML's writer heads its list with
   `N_POINTS`, a µs table, and a column heading among the comment lines between the list and the bank's record before
   it. The heading is the full column list `d-spacing Sigma^2 Gamma Alpha Beta Shift` or the time-of-flight
   equivalent starting with `TOF`. Only FullProf's `for pattern # n` suffix, with a positive decimal index, can
   follow the columns. The bank's own `TOFRG` (µs)
   and `D2TOF` (d to µs) place an unstated axis as d when the knots reach `TOFRG` through `D2TOF`, and as µs
   when they reach it directly. `NPROF` says neither, since CrysFML's reader skips it. Only a d table becomes a bank.
   Explicit declarations must agree, and an unstated axis needs unambiguous placement. A d table's knots are
   finite, positive d-spacings in strictly ascending order on load and export. Outside a declared d table
   the engine holds the nearest endpoint and warns for the painted reflections. edi's writer heads its table by d
   and states its row count after the list keyword,
   so a table it writes, standalone or beside a PCR, reopens without `TOFRG`. A PCR export names every bank's
   resolution file before writing any. The PCR reference is one unquoted line. A portable ASCII source basename
   may be kept. Other source names and case-insensitive collisions get a numbered basename. A `GEOM` line in
   a TOF file is metadata, as to CrysFML. `ASYMM` is `ASYM`. GSAS-II's files split and strip as Python does, at any
   Unicode white space: a bank header, an item's line, and a legacy record's values. A legacy bank's records are
   read as GSAS-II reads them, every one it reads: IRAD a whole number (a CW one a source of GSAS-II's table, 0 to 7),
   DETAZM one number in either beam mode, the TOF FPATH1 a number, and every coefficient row of the profile set,
   numbered from 1 without a gap, four coefficients a row as GSAS writes them and the last row the rest, its terms
   past the stated count zeros. A TOF bank's incident spectrum reads as GSAS-II reads it: `I ITYP` a whole type and
   two bounds, and types 1, 2 and 4 their ICOFF and IECOF rows (four values each, twelve in all) and IECOR records. An INSTPRM section declares its wavelength whole and once: `Lam`, or `Lam1`, `Lam2`
   and `I(L2)/I(L1)` together (an X-ray doublet). An INSTPRM section of any Type may hold the sample items GSAS-II writes with it
   (`Diff-type`, `Gonio. radius`, `InstrName`). Every reader takes a line
   ending in LF, CRLF or a lone CR. A MAUD range bound is a scalar of its data set, never a loop column, and holds one value. A MAUD
   instrument's loop names its columns, and its item holds one value (a second is no one's and refuses the instrument), and a property MAUD writes
   as an item is never read from a loop column. A MAUD instrument's angular calibration is read with the object that owns its coefficients (MAUD's object
   markers, matched without regard to case or leading white space). Every object enclosing a bank must close in
   order within its data block, including the Instrument's root when present and any enclosing data set. An
   unmatched close invalidates the block even outside an active instrument. An unfinished object outside any
   affected instrument makes its data block incomplete. A flat legacy instrument can end
   with one Instrument close. An object claims its device until the matching object close. A second device within
   a still-open claimed object refuses both. Sequential unmarked devices at block level can follow one another.
   The closure rules apply even when asymmetry is off. In a marked instrument, the device declaration names its
   own enclosing object. Legacy files may also use the historical Instrument marker. The instrument's range and
   scan belong to the nearest enclosing data-set object or, by default, its data block. A renamed Instrument
   has the same scan owner. A range or measured scan shared by multiple instruments is ambiguous. Without markers, the
   selected
   calibration's when it declares the name, else the Instrument's):
   `Instrument disalignment` (MAUD's default) shifts by its own constant, `no ang` by the Instrument's with the
   opposite sign, and `Polynomial Angular` by its constant when its slope is one. The Instrument's offset is inert under the
   other two, as in MAUD; a non-zero coefficient of another calibration object is refused and its intensity
   calibration none: any other moves or scales every point, and is refused by name. A MAUD CIF is framed as any CIF first, so a block that does not
   frame or a code given twice refuses it. Which
   blocks there are, whether a file is MAUD's, whether it names its schema, which tokens are a MAUD instrument, a
   loop header or its values, so nothing inside a comment, a quoted value or a text field decides them; a CIF found
   to be MAUD's is read from the same bytes. MAUD or edi's own is told block by block, so a MAUD block beside native
   ones adds its instruments (named by the block) and never hides them; a file of MAUD blocks only is read as MAUD's
   whole. A pdCIF calibration loop's coefficient is decoded like any value, never sliced as text, and its power is the
   Real pdCIF types it (`1.0` is power 1), compared exactly, so `1.00000000000000001` is no power edi draws. The two
   spellings of each calibration column share a name for both duplicate detection and column lookup. A data block
   declares the category in one loop with all its columns. Scalars and split loops are refused before reading row
   values or resolving diffractogram links. The term id, diffractogram id and coefficient uncertainty are read
   from the same row. The uncertainty is a number. pdCIF keys a row by its diffractogram, and a bank is one
   calibration, so a loop holding the rows of two diffractograms
   is refused, never merged by power, and a term id is a Code (one word, matched without regard to case) naming one row. Where the loop has a key
   column, every cell of it is one stated scalar: a CIF 2.0 list or table (as the lexer reads it, so a CIF 1.1 bare
   `{t1}` is a scalar), or an unquoted `?` or `.`, is refused. A block owns its stated scalar `_pd_diffractogram.id`
   record. This parent is a single stated Text item, checked even for an implicit link. A calibration with
   neither link nor parent is also accepted. An omitted `_audit_dataset.id` leaves the key local. A stated
   dataset key must be a unique Word within its block. A grouped block contributes its parent key to each
   dataset independently. An explicit link needs a local match and is ambiguous if its key occurs twice in one
   dataset. Other parent IDs in a dataset can coexist with the target in a companion file. The coefficients
   stay in the selected instrument block. A block declares each name once, as an item or a loop
   column, two spellings of one item (a name and its alias) counting as one, checked on its own text before any loop
   is mapped. A CIF 2.0 file keeps its heading first, so its lists read as they did. An
   item named twice is refused before an unset occurrence could be dropped. A CIF block must name `_peak_profile.function` and state every resolution term its
   kind and calibration law use; under the table kind that means the block's one `_instrument_profile_table` loop, with the axis
   and every width column its beam mode reads and no other column but `id` and `centre_shift`, the same loop a
   project's reader takes, which refuses a missing column as crysta's does rather than read it as zeros. The loop
   replaces the width laws. A table still needs the declared profile's asymmetry terms, including both FCJ
   apertures when one or both are zero. A second wavelength comes with its ratio. A block lacking a required
   value is refused with one message naming every missing
   item, and nothing changes. A bank is chosen by its own name only, which must name one bank; a bank whose own
   lines do not frame or parse, in a file of several of any format, is refused only when chosen, and its lines never
   decide how a sibling is read (a FullProf TOF bank is Res=6 by its own lines unless the Res is stated, and the file
   states it only in its heading, before its first directive; nothing after the last END is read). A bank keeps the
   name its file declares, a lone one included (a lone `#Bank 7` is bank 7, a GSAS bank its `INS n` number, a CIF
   bank its block's name), and the record and the saved project keep that name. A GSAS-II section is named by its
   header, as GSAS-II selects it, whatever its `Bank` item says (GSAS-II writes the two separately); in a file without
   headers the `Bank` item names its one bank (`Bank:1.0` is bank 1). Any comment naming `Bank` is a bank header, as
   GSAS-II reads it (its number the second word before the colon), and one whose number does not read refuses the
   file. Each is read as GSAS-II reads it: a header's number with `int` (a sign and digits, `+2` and `0002` are bank
   2, `2.0` is no header), a Bank item with `float` and then exactly whole, never rounded; anything else is refused.
   Every record GSAS-II splits is `name:value`, so a blank line, `;;` or a trailing `;` is refused, and so is a
   record after a comment, where GSAS-II stops reading the bank. The other integer codes (FullProf's PROF, NPROF and
   table counts, GSAS's PRCF type and count and BANK) are integers as written, never decimals rounded to one; a
   `#Bank` line inside an open multi-line item frames nothing. A GSAS record given twice refuses the banks it belongs
   to; a PRCF line is all numbers or label–value pairs, and past its stated count only zeros. A look-up table states
   one count on a line of its own, and one broken by FullProf's D-spacing report without a count is refused; a PRCF
   header is its type, count and cut-off, all numbers. A MAUD loop whose last row is short, which has no values or
   values without names, a MAUD item with no value, and a name the instrument reads declared twice (an item, a loop column, or both),
   refuse the instrument, and so does a measured loop naming a column twice or a data set declaring a bound of its
   2θ range twice (the instrument's own line included). A property MAUD holds as one value (a flag, the
   truncation, a model or radiation kind, a monochromator angle, the polarisation ratio) given several values is
   refused, and a flag is `true` or `false`; a `data_` token opens a block wherever it stands on its line. A
   MAUD tube is unpolarised (MAUD's default polarisation ratio 0); a stated nonzero ratio is refused, and the
   monochromator angle is taken only when the file gives one. "Save instrument file as…" writes FullProf `.irf`
   and GSAS-II `.instprm`.
   Edi's own instrument file ends in `.edi` (since 26.21; before, in `.cif`, with the same contents). It is written as
   `.edi` only, and a `.cif` is still read. An `.edi` of a project's powder experiment is read as well: its instrument
   is taken, with the corrections added in, and its data, phases and background are not. Its loops may be empty, and
   its numbers may carry the uncertainty as a project keeps it, `0.231(0.0078)`. An `.edi` of a single crystal, a
   structure or a project's settings has no instrument to load, and the refusal says so. Where that experiment's widths
   are combined ([ADR-0143](0143-peak-width-model.md)), its sample's broadening comes along as
   instrument width, and the load's note says so. An experiment that has such a note from its own instrument file
   passes it on. The record names the format `edi`, or `cif`.
   A standalone instrument export writes a calibration snapshot in IRF, INSTPRM or EDI. Where a correction and
   the source law use the same basis, the snapshot includes their sum. Export names a correction the format
   cannot express, including a width correction on a lookup table or on a different angular basis.
   A native experiment import adds a new name with the declarations in that experiment file. Project relations
   are read when opening their native project. Measurement swaps and cross-project calibration transfer are left
   to a later change. To fit another sample, export the standard's fitted instrument and
   load it into a new experiment before loading the sample's observations.
   Set the experiment type before loading its instrument or observations. Clearing a calibrated term takes another instrument file or a
   new experiment.
8. **FullProf.** A standalone IRF reads its heading's Res or IRESO declaration, including the
   equals and colon spellings. A pcr beside an `.irf` imports as the file plus the pcr's own terms: U and X are the
   strains, Y with LorSiz the Lorentzian size, GauSiz the Gaussian size, V and W the correction; the export writes
   them back the same way, with the `.irf` beside it. Every table gets a companion `.irf` on export, including
   native tables without a source filename. An active CW Z or two-theta width law needs a law companion
   because the bare PCR has only tan-law U, V, W, X and Y. Export refuses a refinement direction or width law
   that the pair cannot express. A CW Res=4 table has no aperture record, so the pair writes S/L
   and D/L in the pcr. For a Gaussian-only Jorgensen table, the IRF writes zero Lorentzian width because
   NPROF 9 would apply any value in that column. The PCR and a CW law companion have one owner for
   the complete wavelength record. A fixed spectrum from the instrument file goes in WAVE. A free
   spectrum or one taken from the project goes in the PCR, which carries its Lambda refinement. A law
   with split file and project ownership of an active doublet is refused. A paired Res=4 table
   uses the PCR wavelength. A standalone Res=4 IRF puts its single-line WAVE and any declared JOBT
   after the counted rows. Edi reads those records, while FullProf reads the counted table and takes
   the wavelength from its PCR. Standalone CW law IRFs also carry the declared probe.
   Both WAVE and the PCR setup triplet are checked before merging equal or disabled lines or taking
   the companion's wavelength. The writers refuse an active pair of equal wavelengths because
   FullProf would calculate one line. The FullProf columns follow what `fp2k` computes, which in
   places differs from CrysFML's notes: the Res=2 and Res=3 polynomials are in 2θ degrees, a Res=4 table has
   three columns, and the Lorentzian size goes in Y, since `fp2k` does not compute LorSiz as Y/cos θ beside a table.
   With Res=6 (Npr 10) `fp2k` ignores the file's epithermal Dtt1, so the pcr holds the whole value, while the
   thermal Dtt1t, Dtt2t, crossover and width add to the file's; the calibration line has seven fields, as in
   FullProf's own examples. A CW FCJ profile with one aperture zero is not exported to an `.irf`: FullProf reads a
   lone aperture as two equal ones, a different profile.
   Y, LorSiz, the correction Y and the Lorentzian size share one law (Y/cos θ), so a pcr cannot keep them apart:
   beside a file a correction Y comes back as Lorentzian size, and without one the size comes back inside Y. The
   split changes and the pattern does not; the FullProf round trip checks that the re-imported pattern equals the
   exported one. Each of the CW columns U, X and Y carries at most one refinement direction. If two independent
   free terms contribute to one column, export names the column and refuses the project. Every declared
   refinement direction must still appear in a written codeword after the profile transformations.
   A linked sum can cancel in one column if its code still appears elsewhere. A pcr's refinement
   code frees what it codes on every term, the crossover law's and the
   corrections included: what a fit can vary lists every engaged crossover term and correction, and a correction the
   file's load clears and the import restores keeps its code. A standalone Res=6 IRF refuses a nonzero thermal offset.
   Paired PCR/IRF writes it in PCR Zerot, and an instrument CIF writes the thermal-offset item.
9. **GSAS, GSAS-II and MAUD.** GSAS-II `.instprm` is read and written, GSAS `.prm`/`.iparm` and MAUD's "Caglioti
   PV" instruments (`.par`, `.mdb`, or a MAUD CIF) are read. Units follow ADR-0097; a term edi has no place for is
   refused, never dropped. A zero offset the file states as the instrument's (GSAS, GSAS-II) is taken and left
   free, while FullProf's is not the instrument's and is not taken. GSAS-II's own `.prm` reader drops terms (the
   TOF γ and σ₀, CW type 3 X, Y and SH/L), so edi follows the GSAS manual and not that reader. MAUD's Caglioti loop
   is FWHM² = W + V t + U t² on tan θ or on 2θ in degrees, its "gaussian" loop the Lorentzian fraction η₀ + η₁·2θ;
   its asymmetry is an exponential tail over the pattern points with no edi equivalent, so it is converted to FCJ
   S/L and D/L, and the note says so with the residual. The conversion has one definition: ten lines at the middles
   of ten equal parts of the data's 2θ range, each a pseudo-Voigt of the file's width and mixing (η kept in [0, 1])
   over the truncation and twenty widths either side, sampled at the data's own step, since MAUD's discrete tail
   depends on it (10–150° by 0.02° without a pattern). The range, step and direction are the instrument's own
   data set's: the innermost MAUD object enclosing the instrument other than its instrument object, within its data block (an instrument with no
   enclosing object owns its block), skipping every object that holds another instrument; a measured loop ends at
   the next object marker. An enclosing data-set object has one Instrument assignment even after the Instrument
   child's close or a flat close. An owner without its end marker is refused, and so is a range or scan in a block two
   instruments share outside data-set objects of their own (two device tokens on one line included), wherever in
   the data set the scan lies, since nothing says whose it is. Each end of a range is the nearest before the
   instrument, else the first after it. In a file of several instruments, one whose data set or conversion fails is refused only when
   chosen: its processing range and
   its first measured loop's `_pd_meas_position` column, wherever it sits in the loop; positions that are not numbers, a loop whose values do
   not fill its rows, or steps that differ by more than 1 % or change direction are refused. S/L and D/L (each in [0, 0.5]) minimise the summed squared
   relative L2 differences of the lines below 90°. The residual is the RMS of the relative L2 differences over every
   line, and above 90° alone, where FCJ's tail turns to the high-angle side and MAUD's does not. A range with no line
   below 90°, or a conversion needing more than 2 × 10⁸ neighbour sums, is refused.

## Consequences

- A project without an instrument file reads, calculates and saves as before.
- An imported FullProf or GSAS-II project keeps the instrument and sample parts apart, so its windows and fits
  follow the source program more closely, and a calibrated standard can be reused for another sample.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Keep folding the instrument into the widths (ADR-0098) | Reversed by the owner: the split is lost on save, and the instrument cannot be reused. |
| A list of instrument items in edi | Rejected: the dictionary's `role` already says it, and two lists would drift. |
| Merge a project-local change into the file's values | Rejected: the file's values could no longer be compared with the file, and a law and a table do not add. |
