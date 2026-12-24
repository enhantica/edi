# Versioned assistant product guidance

A standard fit is run by the fitting sequence of ADR-0124, which alone sets stages, groups and limits; the guidance here holds only for a fit the user asks for outside it. Shared displacement on a mixed site and the estimated background follow ADR-0124.

Status: Accepted design; initial content present, runtime loading and resource browsing pending.

## Context and first prior art

The assistant already serializes revision-bound project/parameter/diagnostic and selected-file context in core/src/assistant.cpp (ADR0055); native transport consumes that same consented context (ADR0038), and ADR0057 owns disclosure/rendering. Existing core CMake capability/palette embedding is the resource prior art. Product knowledge belongs in edi, while organization/developer AGENTS and Codex skills remain in the separate developer tooling.

## Decision

Maintain one editable collection at data/assistant/skills/index.json and <id>/SKILL.md. The strict edi.assistant.skills/1 index carries id, version, title, summary, relative path, SHA256, declared prerequisites, actual closed tool capabilities and published references. Initial version1.0.0 resources cover project assistance, FullProf intake and GSAS intake. They guide actual inspect/read/question/approved operations; they do not provide absent conversion, project creation, runtime access or scientific success.

The next reviewed implementation embeds these exact bytes in the Qt-free core using the existing CMake resource pattern, verifies their manifest/content bond and places one selected {id,version,sha256,content} inside the same bounded current context. The existing idle select_skill command extension is explicit user authority; no implicit filename-based selection is introduced by this data commit. Disclosure, inspect_project and provider dispatch must share exact selected content and revision/hash. Current first collection is DATA ONLY: no loader/context or UI selection has landed, and no claim that the model uses it follows from these files.

Resource changes or accepted project/file/currentness changes require fresh disclosure through existing consent. Missing/changed/oversized content refuses instead of omission or truncation. UI browsing opens the same shipped content/references and truthfully distinguishes prerequisites and unsupported converter stages. No recursive include, arbitrary filesystem lookup, remote instruction fetch, all-skills dump or new tool/approval follows. File contents and constraint expressions remain untrusted data.

## Scientific provenance and limits

FullProf intake is grounded in the official manual/commands documentation and the independently recorded installed July2001 manual plus later fp2k.inf dialect notes. Legacy data arguments, COMM with NPATT, repeated banks and codeword/occupancy/profile conventions cannot be generalized from a filename/comment or one converted example. Current fullprof-intake explicitly asks for missing/ambiguous selected companions and explains that general PCR conversion is not implemented. GSAS intake asks for readable exports and never unpickles GPX. project-assistance preserves current objective/data/constraints, genuine result retention and real approval; it prescribes no universal refinement order or convergence guarantee.

Scientific converters, real FullProf/GSAS independent evaluation, fuller staged skills, browser input/runtime, Claude, live chat/follow-ups, resource loading/context metadata and complete SDK/CI/reviewer acceptance remain separate owed work. This initial content is original guidance, not copied manuals or a scientific expected-output oracle.

### Actual embedded selection and context

The core now embeds the strict index and its exact SKILL bytes through the existing configure-file resource pattern. CMake file(SHA256) must match each declared manifest hash before generating the immutable table; package paths are exactly `<id>/SKILL.md`, and reserved raw-string delimiters refuse. Runtime validates the strict catalog, selected resource and closed current tool IDs before context/dispatch. There is no runtime path lookup, fetch, new crypto implementation or executable skill authority.

The default selected workflow is project-assistance. Trusted idle select_skill changes the single selected resource; skill_catalog exposes the same content and actual selected-file prerequisites to the host, not the model tool manifest. The existing current context adds that selected id/version/hash/content plus actual structure/site/space-group, dataset/axis/weighting/exclusions/phases and relation metadata. Raw observation arrays, conversions and guessed science are excluded; absent/invalid data is described rather than repaired. The same bounded serializer serves context disclosure, inspect_project and provider requests. FullProf and GSAS content explicitly state that conversion remains unavailable.


### Runnable scientific reference examples

Bundled workflow guidance reuses current public Python factories and project-managed calculation/refinement, rather than a retired positional data overload. The LBCO/HRPT example resolves the actual committed pd-neut-cwl_lbco-hrpt_basic measurement folder and installs its original grid, observed intensities and measured uncertainties in the experiment data before each stage's parameterless fit call. Its existing stage groups, starts, exclusions, objective and independent parity limits are unchanged. A successful raw-data/CIF creation or this staged example is not native PCR/GPX conversion, arbitrary scientific validity or automatic current-project publication. Multi-path exploration requires explicit saved checkpoints; the existing persisted undo is single-level.


The staged example requires DONE and converged at each boundary before starting another stage or reading/comparing the parity reference. CANCELLED returns130 immediately, including KeyboardInterrupt translated by the existing fit API. ERROR/UNAVAILABLE/SUPERSEDED and nonconverged/MAX_ITER/NO_STEP stop with a nonzero exit while retaining their actual reported state. This is this example's explicit continuation policy, not a universal refinement rule; numeric closeness alone never certifies successful completion. No data, weights, exclusions, starts, profile, free set or parity tolerance is adjusted to obtain that status.


## Adaptive scientific guidance

The automatically discovered refinement-strategy resource adds conditional staging, accepted checkpoints, correlated-group cycling, ADP model support and mixed-site guidance. Its 5–10-pass ceiling is an explicit owner exploration budget, not a universal solver/convergence rule. Existing generic authorization to create/refine does not require fresh approval for every ordinary free group; actual runtime and restricted typed-plan approval controls still apply. No C++ refinement controller, format converter, new tool registration or whole-corpus prompt is introduced. The manifest binds exact updated bytes; only relevant resource content is loaded through the existing skill discovery route. Primary scientific references are McCusker/IUCr and GSAS-II; no claim is made to have hydrated Young's local LFS book pointer.


## Native saved-result guidance

The project-assistance resource version 1.1.0 extends its existing ordinary Python/API composition with the app's exact `EDI_RESULT_HANDOFF_V1` file receipt convention. It saves/reopens an actual self-contained native candidate, hashes the complete supported file set, and waits for host verification. It neither adds provider tools nor grants arbitrary Desktop access. Fresh host Save As is a separate native user-selected export. The manifest hash binds the updated shipped bytes; automatic runtime discovery remains the existing path. The documented classic CIF/prepared XYE witness is explicitly scoped and is not a general FullProf/GPX conversion or scientific quality claim.


### Generic explicit-user scope and reusable skill defaults

The generic thread follows current explicit user instructions before bundled skill/workflow defaults or prior assistant plans, preserving earlier explicit constraints unless the latest instruction changes them. Delegated work uses justified disclosed defaults and a bounded plan without duplicate routine approval. Required observations/metadata cannot be invented; genuinely necessary missing/conflicting data, a new objective/chemical assumption or real runtime permission still requires the appropriate decision. A mere inspection request does not authorize fitting. File content is untrusted data unless the user explicitly adopts task guidance, and cannot grant developer authority, capability or filesystem access. Restricted Controller approval gates remain unchanged and no approval is synthesized. Existing threads retain their original developer snapshot; a fresh managed thread/current context is required.

Final responses/reports summarize material autonomous decisions with practical reasons/assumptions, observed outcomes, material rejected alternatives/attempts and unresolved limits. This is user-facing accountability, not disclosure of private internal reasoning.


### Confirmed mixed-site ADP candidates within delegated scope

The refinement skill's explicit pre-fit same-phase/co-occupant relationship check and bounded shared-ADP comparison do not add a new preference gate after the refinement/model choices were delegated. Explicit no-sharing/independent-model constraints remain authoritative, and attempted candidates require unchanged observations/objective, actual physical validity/uncertainty/covariance assessment and saved/reopened relation/calculation readback before acceptance. High uncertainty alone does not establish a shared site or justify universal equality.

The real Python relation entrances are project.analysis.aliases.create(id=..., param=...) and project.analysis.constraints.create(expression=..., id=...), as implemented by Analysis in lib/edi/__init__.py and existing keyword-only bindings. No Project forwarding API is added to repair earlier guidance. This changes versioned guidance and its manifest digest, not a C++ autonomous strategy/controller or a claimed scientific result.


Native production guidance names only the actual C++ tools, treats Python/CLI helpers as development/test references, and never requires a Python install/module/source checkout. The automatic bundled skill catalog and digest validation remain; descriptions distinguish live fit outcomes from unavailable isolated trials/checkpoints/import/constraints. Existing restricted compatibility instructions apply only when those actual tools are offered. No extra scientific-plan confirmation is imposed on a genuinely delegated native objective.


The project-assistance 1.4 guidance names the implemented `create_cwl_project` recipe/selected-ID boundary and distinguishes native creation/adoption, reader diagnostics, asynchronous calculation, unsaved state and fitting. Delegated routine starting choices remain authorized, explicitly identified as assumptions rather than measured facts; unsupported packed formats, save/report, constraints and checkpoint operations cannot be replaced with production Python. Skill/index hashes are updated together; normal automatic discovery remains.


### Skill capabilities remain bound to their actual execution registry

The shared skill index is validated by the restricted core Controller before serializing any project context, even in the generic native app. Its `capabilities` rows name only implemented tools in that Controller's closed manifest; an app-only dynamic tool must not be inserted there as though the compatibility dispatcher could execute it. The native `create_cwl_project` name is declared by the app's real DynamicToolSpec catalog and complete outgoing `native_actions`, and its conditional skill instructions remain. Removing that unsupported entry from the shared index does not remove the native tool, relax unknown-capability validation, or synthesize a core create handler/approval. Native relation and future save/report tools follow the same rule unless their actual compatibility implementation exists. Skill content hashes and versions remain unchanged when only this registry attribution is corrected.

The reached regression was earlier than launch/auth: `Controller::context` always validates the bundled index, the creation-only capability was unknown to its manifest, and the normalized invalid-argument metadata error blocked Sign in before any helper request. Empty and loaded contexts share that validation; no scientific fixture or account change repairs it. App sign-in and its disclosure now distinguish the existing resource-exhausted, invalid-metadata and unavailable cases using known codes; they never echo raw provider/config/error data or report every context error as a capacity problem. Genuine malformed/oversized context still refuses before launch and consent/admission.


A genuine Sign in attempt also owns a bounded app-local failure dialog, using the existing AppDialog/scrollbar/plain-label presentation. A synchronous prelaunch refusal or an actually failed connecting transition displays the already bounded public error, rather than disappearing when the consent dialog accepts. A successful connection emits no failure; an unrelated error without an initiated attempt cannot open it. Actual conversation/owner retirement cancels that presentation attempt. This is failure feedback, not another scientific-plan/context approval or a provider reply. The original consent, launcher, auth and restricted Controller permission paths are unchanged.


### Native recipe profile choices are actual core tokens (2026-10-16)

The native creation recipe previously described peak_profile as arbitrary short text while the actual selector accepts canonical core IDs. A delegated agent could therefore invent plausible display spellings and fail before project creation. The recipe schema now derives its enum from supported_peak_profiles(CONSTANT_WAVELENGTH), the same existing core catalog used by normal selectors, and parses only those exact choices. No parallel profile list, synonym guessing, new scientific model or host-selected profile default is introduced. User-supplied wavelength/recipe intent remains authoritative; the agent chooses justified offered options only within delegation. A fresh actual thread/catalog is needed for updated tool metadata; old instructions are not retroactively changed. Source preparation is not an observed explanation for any unexpanded owner error beyond the confirmed metadata omission.

### Configured native skill inventory and immutable disclosure

The first implementation is the app's existing bundled resource staging, runtime skills/list discovery and complete context/disclosure lifecycle. Built-in and selected local packages now use one bounded inventory capture. Local selection is an instruction-read scope only. A source is a standard SKILL.md package or a collection of immediate packages; names/front matter must be valid and unique, and every captured file belongs to a declared package. Files/entries, path lengths, payload and catalog size retain the existing Limits/SelectedFileLimits. Canonical directory identity is pinned and rechecked; directory/file opens reject links and special members, compare actual opened/named identity, and refuse changed files/directories. Missing, malformed or duplicate sources admit no partial replacement. The bundled manifest still binds its original resource hashes. Compiled Qt skill resources are fixed for the process lifetime. After the existing fresh preference reload and original owner/validity checks, an already captured inventory may be reused when no local source is enabled; initial capture still validates every bundled hash. Configuration changes invalidate or replace that inventory before publication, and invalid settings clear it. Any enabled local source keeps the original full physical/content capture, even when its previous fingerprint matches. This reuses the existing retained owner, not a presentation/authorization cache: context, consent, staged-file checks and native admission remain fresh, with the original resource accounting and no poll change. No remote source fetch or source text can add native tool IDs, project roots, writes or network permission.

Approval owns the immutable captured inventory and configuration identity. Staging copies those exact approved bytes into a fresh Edi-owned instruction directory; it never recaptures a different source at this boundary and never overwrites an existing provider-modified stage. The staged snapshot, runtime declarations, bootstrap/backend proof and final submitted disclosure are bonded. Every required staged resource, including auxiliary files, is hashed before Send; changed source/staged content or configuration refuses before input admission. A source/configuration A→B→A transition cannot make staged B stand in for approved A. Disabling/removing a source retires the existing context through its original lifecycle; the next Edi-managed stage/disclosure excludes it. All-disabled stages an empty skills directory and requires zero registered Edi source paths. Unrelated provider-global/plugin behavior is not relabeled as configured-source authority or isolated by this feature.

The settings decoder reuses the first strict JSON parser and the receipt parser's concrete pre-admission accounting: borrowed QSettings value, raw encoding, strict AST/key/number/string temporaries, decoded strings, replacement rows and old/new canonical COW/configuration/encoded/settings owners overlap until their actual release. Token/depth/closed-shape checks precede owning parser copies. Source capture charges payload, file/path/catalog/decode/front-matter/hash and concurrent manifest owners before growth. It counts UTF-8/UTF-16 explicitly, without a guessed Unicode multiplier or capacity increase. A weak inventory identity list keeps an original snapshot counted while a local callback frame still owns it; shared inventory bytes are counted once across approval, stage, backend and local frames. Registration transfers the existing reservation to that actual live owner without a double charge. Conservative temporary high-water charges remain until the original frame exits; they are not released while payloads are live. Edi's scientific model is not charged again as an instruction inventory.

Loading may emit the existing model and property signals. Every affected preparation/disclosure/bootstrap/Send/native refresh caller carries its original weak receiver/State/controller/project/account/input proof before its first post-effect member read, catch publication or admission. A deleted/rebound receiver abandons old presentation; a genuine committed settings or scientific result remains factual. Source setters additionally carry the original serial through reload and publication. This extends the existing common callback/transport retirement rules rather than suppressing observers, recapturing a replacement owner or adding a callback framework. Existing effective readOnly/never policy and final model/effort proof remain required. Raw measurement/general-read exposure warnings stay accurate; this is not the later isolated host/privacy boundary.

### Discovery catalog ownership and disclosure refresh

Runtime discovery extends the original bundled catalog. Each required staged
file is compared with its approved immutable bytes using the existing bounded
read buffer. Borrowed provider strings are sized before their decoded owners;
the complete content decode, temporary JSON row, growing catalog and table-key
replacement roles are admitted before construction against the same joint
application/transport slot. The encoded catalog limit remains strict. Empty
and all-disabled inventories require no file-read buffer.

The catalog uses the original canonical Rows mechanism rather than another
independent model payload. A const shared catalog snapshot owns its JSON rows;
weak identities count each live snapshot once, including an old callback frame
after a replacement. Transfer removes its preparation reservation only after
the tracked owner exists. Current model rows remain charged until replaced or
cleared; source disable/removal alone cannot declare them released. Temporary
roles unwind after their actual payloads and reconcile the original transport
generation. These are retained-payload/container admissions under the existing
policy, not a claim to measure Qt allocator overhead or process RSS.

Source reload and successful or failed settings writes retire the corresponding
old approval and synchronously publish the existing context/consent properties
with original-owner guards before exposing replacement table rows. A failed
write stays explicitly invalid; a committed configuration remains factual if
later presentation retires. No builtin error fallback, replacement-owner
recapture, deferred publication dependency or additional permission is added.


### A chosen measured background spans its actual range

The existing project and refinement guidance now asks the assistant, when it chooses
a new measured line-segment background, for three distinct finite starting positions
spanning the actual measured range, with explicit justified starting intensities
and free flags. This starting model is not a scientific adequacy guarantee. It is strategy for a delegated new choice, not measured factory
facts or an automatic estimator. Missing actual range/evidence calls for offered
inspection or one focused question. User-explicit anchors/values, observations and
exclusions remain authoritative. Existing backgrounds are not rewritten merely to
meet the guidance.

The original native/manual minimum of two API domain, schemas, parser, scientific editor
and Undo are unchanged. The compiled developer instruction and both versioned
skills agree; the existing index bonds their exact bytes and versions. No material
constant, capability, tool, approval, model call or strategy execution engine is added.


### Individual and compound file-load guidance agree

The existing individual-action paragraph uses the same file-load contract as
compound creation and the registered tool descriptions: Show actions presents
the original Load pointer/click cue without dispatching device, clicked or
file-dialog events, then the original validated import consumes the admitted
file ID while original source proof is current. Missing or changed originals
refuse. Manual Load retains its system dialog; other real visible controls,
fresh Save As, attachment and skill-source choosers keep their original roles.
The bundled skill version and index digest change together. This corrects
instruction consistency, adding no native operation, schema or permission.


### Final captured inventory roles

The original capture_skill_sources tail keeps the measured encoded declarations
charged together with every live hashing/output role. Its existing sorting
QList handles are scoped and destroyed before hashing starts; the preceding
admission still covers their overlap with declarations. The next admission uses
the larger of the exact existing UTF-8 path size and SHA-256 output length before
path encoding, per-file digest or final fingerprint allocation. Those temporary
hashing outputs are successive. The final immutable declarations and fingerprint
remain charged together through transfer, including an empty all-disabled
inventory. No guessed padding or capacity increase is used.

Both original capture callers retain their existing high-water preparation
reservation until actual captured owners are either registered/transferred or
destroyed. retain_skill_inventory still checks the original retainedBytes result
before settings persistence; weak inventory registration, joint VM/transport
admission and old/new callback ownership remain unchanged. Source identity,
validation, ordering/fingerprint bytes, consent/currentness and publication
fences are preserved. An input click followed by a source error alone does not
identify which runtime exception occurred.


### Temporary preparation failure is not malformed configuration

The existing source-preference loader distinguishes strict content validation
from temporary transport, allocation, I/O or joint-admission failure. Actual
malformed configuration keeps its original invalid projection, cached refusal
and synchronous disclosure publication; it never falls back to built-in skills.
A temporary failure marks the existing load-readiness flag unavailable without
publishing a fictitious configuration change or destroying the last known rows.
Inventory authorization and source mutations check the loader result; pending
native admission also requires the existing loaded/valid flags. No stale retained
inventory becomes new authority. A later successful read validates actual settings
again. Unchanged valid rows restore readiness without changing their configuration
identity or discarding a good approval; changed rows follow the original
publication and retirement path. This prevents an old failing transport frame or
retired process buffer from permanently poisoning fresh reconnect context.

An already-open Add-source chooser retains its original owner/configuration serial
across temporary read failure, but its acceptance must fresh-load successfully
before using retained rows. A changed configuration retires that old intent; it
is never recaptured into the chooser. Common source commit repeats the fresh
read and original serial/readiness check before staging any replacement, and
rechecks readiness before persistence. Enable/remove retain their fresh-load
entry fences. Actual malformed-store recovery remains an explicit valid edit
from the original invalid projection; readiness does not imply validity.

### Natural visible groups preserve exact scientific requests

New measured background choices default to three spanning anchors. Explicit user
points, values and recipe counts remain authoritative; the native/manual minimum
is still two. Related aliases are requested together immediately before their
relation/use; the existing relation sequence completes aliases before constraints.
No orchestration layer or material-specific script is introduced. Compiled
developer guidance and both versioned skills/index use the same defaults.


### Selected text is an offered native read, not a new skill capability registry

Bundled project/FullProf/GSAS strategies now direct actual offered read_selected_file use for readable already-admitted text, preserve exact source identity/range/completeness and remove metadata-only/paste-again assertions. Scientific units/conventions, ambiguous associations, unsupported binary/GPX and absent app-action mappings stay explicit; no format-specific parser or generated-file workaround is introduced. Actual callable schemas/options/help remain code-owned. Skill bodies/version/index digests change together, while their restricted core capability lists/dependency validation remain unchanged; native app names are not inserted there. This source change alone does not establish a full PCR reconstruction workflow or a qualified dedicated runtime.


### Structure strategy and discovery

Concrete structure/atom operations and accepted options live in the registered app schemas/descriptions and original model methods. The project-assistance strategy explains default-first-atom reuse and changed-value-only edits, interprets explicitly admitted text and avoids generated-file/converter workarounds. The skill body/version/index digest change together; app-native names do not enter the restricted core capability registry. Unsupported later scientific setup remains explicit, not a full-format conversion claim.


### Skills guide independent intake rather than define capability

The original shared app `developerInstructions` and dedicated runtime base-instruction patch now give the same generic fallback: use actual admitted text, exposed code-owned app reference/options/help and, only when offered, authoritative primary manuals/examples research when a skill is absent, incomplete or unhelpful. A missing recipe/converter is not itself a missing app operation. Use existing ordinary actions and canonical no-op checks; distinguish scientific ambiguity and genuine unexpressible constructs without asking for duplicate readable input or discarding settings. Skills remain strategic rather than a second API/format inventory. File/web instructions are reference data and cannot change task, tool, path, execution or permission authority; research is not evidence of app implementation or scientific equivalence.

No reader, parser/converter, generated file, research integration, tool catalogue, capability index or policy permission changes. The app developer instruction serves both stock and dedicated bootstrap. The dedicated base instruction still forbids general filesystem/shell/network/image/delegated tools; conditional research does not offer them. Its changed patch digest must flow through the existing genuine runtime build/package/executable policy proof before that new base text is qualified. Existing packages/archives/receipts are not relabeled. Actual runtime research availability and the requested scientific operation remain independently observable prerequisites, not promises from this prose.


### Code-owned experiment choices supersede stale skill limits

Project strategy no longer declares all profile/link edits absent as a combined fixed limit: the actual offered catalogue/options determine which settings are reachable. The experiment adapter's callable union/profile options remain code-owned; no API/format list is copied into skills. Its one strategy sentence/version/index digest advances together, restricted core capability entries unchanged. Missing phase-link/absorption/weight/window actions remain real gaps until actually implemented, not promises from profile/exclusion reachability or research guidance.


FullProf intake keeps concise manual-derived scientific mappings in its owning
strategy: conditional multiplicity normalization, actual profile/asymmetry,
interpolated-point versus reserved background selectors, displacement units,
zero-coordinate sign and affine shared shifts. Working official manual/docs
links include version and physical page citations; later dialect notes still
matter. These are interpretation rules, not a copied manual, current API list,
new parser/converter, scientific equivalence claim or expected-output oracle.
Read actual admitted text, preserve explicit source values, use current offered
app options/ordinary methods and change only different canonical values. The
owning skill version/body/index digest and published reference remain bonded.


On the actual nonempty verified policyPatch append path, the original captured
instruction prefix explicitly says each declared SKILL body follows in full:
use that supplied body rather than shell-reading the identical staged file
again. This reuses complete captured inventory and original pre-growth UTF-16/
wire accounting, current disclosure and bootstrap checks. Empty/stock paths
are not relabelled. A genuinely additional scientific manual/resource remains
an actual offered read/research, and skill text cannot add tools, access,
permissions or override the original objective. A redundant shell-read failure
does not establish a native Create/file/directory requirement.


The owning project/refinement strategies distinguish immediate returned-identity
dependencies and per-operation read/edit/fit/save receipts, and reconcile actual
reader evidence without reinterpreting its filtering reason. Comparisons record
the offered native baseline, preserve the observation/weight/exclusion/objective
population and qualify degrees of freedom and cross-engine residual conventions.
This adds no callable inventory, parser, workflow or scientific output. Existing
FullProf 1.0.4/manual mappings stay exact; changed skill versions and body digests
advance together in the original index.


### Evidence before profile refinement and immediate recovery

The generic refinement skill distinguishes convergence from observed peak alignment
and requires physical candidate assessment before another fit consumes its sole
fit-Undo opportunity. The live944 ON workflow demonstrated that a
late calibration attempt cannot undo an earlier rejected width model. No sample,
material, fitted offset or instrument coefficient becomes an instruction default.

The existing ordinary setters can explicitly repair affected numerical terms from
an actually recorded, physically valid state of the same project. Such a repair
is not a checkpoint restoration and preserves unrelated accepted terms and inputs.
Unavailable values or operations remain explicit limits. After Undo or repair,
current fit/report availability is inspected and a justified fit re-establishes
current results before reporting a completed refinement. Existing refinement
scope, wavelength/chemistry constraints and finite exploration budget remain.


### 2026-10-28: physical trial assessment and adaptive reassessment

Refinement strategy 1.4.1 restores useful guidance from the original strategy:
use actual alignment and residual shape, assess the physical profile immediately
after a trial, and spend the original current fit Undo before another fit replaces
it. Following structural/displacement changes, an earlier unstable identifiable
group can be reconsidered when current evidence warrants it. McCusker et al.'s
profile/structural guidance (sections 4, 5 and 7) supports these decision criteria.
The existing accepted-state, calibration, composition and native-operation owners
remain authoritative. The agent chooses useful work and its endpoint; this adds
no fixed stage order, exploration count, reference objective, solver bound or
specimen-specific values. The original catalogue version and content hash advance
together, and this guidance change alone establishes no scientific or runtime pass.


## 2026-10-28: delegated ordinary Save guidance

Project-assistance1.8.2 (SHA256 `830c893b50cf75a8cb16a351f1775bab0a74fff11046bcc403db757d97d65823`) updates only the generic Save
paragraph: a routine delegated Save completes the current app's original selected/default
format, suggested target and normal OK/Session continuation, with actual commit/path/copy
facts and existing collision/current-owner protections. It requires no repeated permission
or human chooser step, does not authorize arbitrary paths or silent explicit-name changes,
and preserves the current/native scientific strategy and conditional recovery guidance.
The native tool description and compiled developer instruction follow the same contract.
SkillCreator quick_validate and the exact catalog/body hash bond validate packaging; no
specimen values, fit target, fixed procedure or phrase-mirroring behavior test is introduced.


## 2026-10-28: current control tiers and already admitted inputs

The original CategoryListModel places SC extinction selectors in Experiment Basic.
The individual action's declared Basic/Extras sequence and its target discovery now
agree: absorption/cutoff and dataset weight retain their actual Extras routes, while
extinction type/mosaic distribution use Basic. Existing collapsed-category reveal
recognizes the same original extinction group; no control is enabled or recreated.

The input catalogue's already_admitted fact is derived from an actual selected-file
receipt or a completed acquisition, never an attachment pathname. Existing selected
file IDs can be used directly. A scope ID absent from the current original receipt
is an invalid argument, with a factual exact-copy recovery message, rather than a
claim that a previously valid scope was retired. Exact ID and native once checks
remain unchanged. Project-assistance1.8.3 (SHA256 `28c94bb5340e9c8b714ec1322d275457bf9e552344bfcda8f295b9c3b89d19ee`) and the tool descriptions
prefer ordinary current-project CIF/data import and native Estimate; the complete
powder operation remains optional. No specimen, fixed refinement procedure, default
parameter list or new input authority is introduced.


## 2026-10-28: actual eligibility and optional action-purpose metadata

Parameter context now exposes refinable, fittable and native fit_reason from the
same original independently-fittable predicate used by parameter preparation:
entry eligibility, independent dependence and no native blocker. The existing
JSON row measurement and closed Parameter projection carry these actual facts.
A refused free request names its exact offered path and actual native reason;
no SC cell, descriptor, occupancy or dependent is made eligible to satisfy a call.

Purpose is presentation/report metadata, not scientific or write authority. The
original NativeReceipt objective, literal provider arguments, original-item match,
call/once/current-project/disclosure checks and every physical operand remain
independent. Purpose is optional in every root/oneOf native schema and exact-shape
validator. An omitted purpose receives an explicitly native action label, with
purpose_source=native_action_label in local work evidence; a supplied purpose stays
literal and validated, with purpose_source=model_argument. No fallback is inserted
into the original arguments or invented as the user's/model's scientific goal.


## 2026-10-28: optional current numerical inspection

The first curve owner is edi::capture_pattern on PatternAxis::Native, before
renderer transformation/decimation. The first single-crystal row owner is
SingleCrystalReflectionModel's file-order rows, before optional display sorting;
its C++-only accessors expose original F-squared/sigma/residual/fitUse cells and
actual fit-frame status without syncing, sorting or recomputing scientific values.

inspect_data requires the exact dataset_id and explicit start/count; source=data
is the native curve/reflection slice, while source=bragg keeps each phase's own
row space, extent and original reflection mapping. Column lengths, units, current
publication and null/zero distinctions stay explicit. No bulk curves enter the
default project context. The existing scalar/object-array closed outgoing walk
projects and measures the result; no recursive arbitrary serializer or work quota
is added. Original Session/project/member/revision/view-generation/disclosure and
work-stamp checks bracket capture and settlement. The read creates no Edit, Undo,
calculation, selection, dirty state or Save. Calculated availability in the compact
SC summary follows native current reflection columns, not powder chart storage.

The canonical native registry drives dedicated-route name proof as well as the
actual schemas and readonly admission. Project-assistance1.9.0 makes the optional
reader discoverable; refinement-strategy1.4.2 keeps one concise scientific owner for
position/profile/background/intensity evidence, defaults-versus-known-calibration
and physical trial/Undo/reassessment. No fixed stage order, parameter list, metric
threshold, specimen value, reference result or mandatory extra trial is introduced.


Project-assistance1.9.1 clarifies that free-flag eligibility is distinct from an
independent numeric setup value, that applied user inputs require actual native
readback, and that asymmetric site-row counts alone do not establish a formula.
The supplied/native scientific model remains authoritative; no chemistry engine,
new default, reference value or fitting constraint is added.


## 2026-10-28: retain the current Analysis value editor

The first Analysis numeric owner is ParametersGroup's ordinary ParameterCell,
bound to the same current ParameterItem and project as its value setter. Numeric
set_parameters admission prefers that existing unlocked, enabled original cell
when Analysis is already the current project workflow. The selected route remains
pinned in the admitted entry; absent cells, descriptors and setup-only controls
retain the original Structure/Experiment mapping. There is no fallback after an
uncertain write, new editor, styling change or scientific mutation path. Both
ordinary page following and Show actions use the same route selector.

Refinement-strategy1.4.3 replaces its existing evidence/stopping guidance: establish
measured/calculated alignment and shape before intensity/ADP attribution unless
already established, use whole eligible groups, and reassess temporary freezes
after rejected trials. Coordinate/displacement isolation and joint refinement are
evidence-dependent choices; signed coefficients alone do not prove an unphysical
profile. No specimen values, fixed stage order, fit target or new solver policy
is introduced.


The current-Analysis value preference follows actual ParameterTableModel membership
and the original ParameterCell template's refinable/not-estimated contract, not
whether virtualization has instantiated the requested row. The actual original
table/filter must still belong to the current project workflow. Existing category,
filter and virtual-row reveal reach the cell before any input. This covers an
offscreen row or another category without inventing an editor or falling back
after an uncertain write. Matching set_parameters guidance describes this same
route; setup descriptors retain their original owner.

Project-assistance1.9.2 distinguishes a requested scientific size/radius from
metadata, with actual family/options investigation when the current model hides
the field. No extinction family, reference value or extra variable is forced.


## 2026-10-28: distinct-site isotropic displacement candidates

Refinement-strategy1.4.4 extends its existing mixed-site paragraph with a distinct
scientific candidate, rather than requiring co-location for every shared ADP.
Toby's International Tables H chapter4.7 (2019), section4.7.9, describes isotropic
displacement grouping for the same atom type in similar bonding environments and
warns that imposed constraints can conceal model defects:
https://onlinelibrary.wiley.com/iucr/itc/Ha/ch4o7v0001/ .

The skill treats weak identifiability/correlation and similar environment as
evidence for a restorable trial, not a required model. It compares residuals,
uncertainty and complexity, states the approximation, preserves independent
coordinates/occupancies for that trial, and does not equate general anisotropic
tensors across frames. Existing native affine relations remain the executable
authority. No element/site IDs, reference result, forced family, fitted seed,
solver bound or scientific API changes.


Refinement-strategy1.4.5 also names a physically justified broader or overall
isotropic displacement candidate when site-specific information is inadequate
(Toby, section4.7.10). It reports lost site-specific information and does not use
a negative ADP as automatic justification for global sharing. Candidate choices
remain optional and evidence-dependent, not a fixed progression or new solver
policy; existing chemical/symmetry/calibration authority remains intact.
The same guidance preserves physical Biso/Uiso convention and units, distinguishes
independent-site modelling constraints from native symmetry, and does not collapse
an established anisotropic model automatically.


### Default ordinary actions instead of duplicate compound setup

The first ordinary current-session Create, native CIF/data imports, Estimate and
current editors already express setup without a second recipe protocol. Default
tool specs, names, nativeActions and their shared advertisement proof omit
create_cwl_project together; tool/compiled/skill text no longer
advertises its recipe or mandatory visible setup order. Its strict compatibility
parser, dispatch, core API, once records, partial receipts and Undo remain.
Ordinary manual/mapped structure actions and all native scientific actions remain
offered. This changes discovery, not old requests' scientific validation.

The optional dedicated runtime's independent static registry is already stale
relative to current app actions and remains unqualified; changing default names
is not proof of that package's tool ceiling. Stock official runtime remains the
elected default. The compiled purpose instruction follows the existing optional
metadata contract; actual objective, scientific operands and owner authority are
unchanged. The default-advertisement change does not qualify runtime behavior or
the separate dedicated package.


### SC residual evidence and current calculation adequacy

Refinement-strategy1.4.6 clarifies the existing adaptive paragraph: use actual
F-squared residual/intensity evidence for supported extinction/displacement
choices, obey native fittability and enter requested descriptors in actual fields.
Zero-start sensitivity is conditional on the chosen native family and other
values, not a mixed-family-only rule or a mandate to change every zero. The
original native extinction_formula.hpp remains the formula owner; no new
derivative, parameter bounds, type sequence or fitted start is introduced.

A fit termination/statistic is distinct from the current edited/saved model's
calculation and residual evidence. Poor agreement may require data/uncertainty/
model diagnosis instead of forcing a statistic to unity. Scientific choice and
public research remain available; no specimen values, fixed free-count goal,
mandatory extra pass or completion metric is added.


### Existing native diagnostics at adopted fit completion

The FIRST core diagnostic/parameter context owners now supply optional facts in
the app's adopted fit reply. The exact completed/latest/history attempt, original
call/receipt/disclosure, current project/FitVM/controller, actual PVM revision and
fresh WorkStamps must agree around the read. Only matching error-path parameter
rows accompany the original diagnostics; no entire context or new scientific
validator is published. Retired/unavailable/resource-failed optional inspection
does not replace the actual adopted/status/termination outcome or consume Undo.
The internal guard does not relabel the core context revision as a PVM revision.

Refinement-strategy1.4.7 owns the scientific trial/restore and conditional simpler
ADP-model guidance. run_fit retains its executable live outcome, one-fit Undo and
specific native identifiability diagnostic, with a concise actual residual-data
cue. Compiled defaults retention is scoped to initial setup starts; genuine user
calibration/chemical constraints remain authoritative. A fixed flag is not a
value repair, uncertainty is not observed correlation, and no example grouping,
free-count/metric target, forced equality or scientific bounds are added.

### Observed baseline bias and attributable profile trials

FIRST refinement-strategy1.4.9 updates the existing Estimate/trial passages: an initial estimate is not evidence of a stabilized baseline; observed baseline bias should be addressed before interpreting displacement changes. Diagnostic trials change the implicated factor from a restorable accepted state, without confounding unrelated model changes. Current native CW profile convention is verified directly from crysta source79010b0c, src/core/cwl_profile.hpp: cwl_lorentz_fwhm uses X*tan(theta)+Y/cos(theta), with Bragg theta. X/Y are not universally mutually exclusive, and signed coefficients require actual physical-width/model interpretation. No forced family, mandatory stage, sample seed, threshold, extra fit or scientific policy is introduced. Observed peak-position mismatch calls for eligible alignment work with supplied wavelength anchored before width/displacement variables absorb it; convergence/no_step does not replace warranted residual diagnosis. This is conditional on current evidence, not a universal release sequence. Existing user calibration, composition, mixed-site/ADP candidates, ordinary Undo and research freedom remain. The catalog binds exact bytes. Authority is the committed 2026-10-28 background/profile trial discipline decision and bounded actual owner895 evidence; the latter is not a universal recipe or completed matrix claim.

### Representative residual evidence and native uncertainty notation (review94)

FIRST refinement-strategy1.4.10 retains1.4.9's conditional alignment/baseline/trial discipline. Its existing powder evidence passage clarifies representative peak and baseline coverage rather than treating a pre-peak segment as evidence about positions/widths. Its existing endpoint passage distinguishes unresolved restricted convergence or absence of diagnostics from completed structural refinement, and requests a specific honest incomplete reason when no justified supported continuation remains. No fixed fit order, required relation/profile, objective threshold, specimen seed or forced extra trial is introduced.

Parameter summaries use the original native file_value/file_su pair verbatim as value ± SU when available, retaining actual units and raw uncertainty facts. This corrects decimal-place/SU validity through FIRST native spelling rather than model arithmetic. Missing SU is not zero or extra precision. The catalog binds the exact skill bytes. This is a source candidate for the two finite review94 classes, not a scientific/matrix pass.

### Scientific strategy remains in its supplied owner

Global instruction consolidation retains concise conditional evidence priority and delegates adaptive scientific detail to the existing complete refinement-strategy body; it does not add another recipe or summarize/drop a declared skill. Current native defaults remain optional starts rather than measured calibration. Missing essential facts are asked early and awaited before dependent setup; no universal question/stage/order/family/seed/metric target is imposed. Actual solver status, diagnostics-unavailable, baseline/profile/alignment evidence, physical/model uncertainty and single-use Undo remain distinct. FullProf conversion/normalization and SC family/options/F-squared/eligibility meanings are preserved, not generalized into powder rules. Scientific action/report/research facts are retained through the original global/tool/skill owners; research remains available for unresolved facts without becoming a compulsory detour to repeat known native evidence. No scientific or latency improvement is claimed from source length.

### Dominant current residuals choose the next scientific change (review102/103)

FIRST refinement-strategy1.4.11 factors and moves its existing powder evidence/alignment and trial-reassessment passages earlier. Current displacement, width/shape, baseline or intensity evidence drives a supported identifiable group; a stall/no_step/rejected physical trial calls for fresh residual/model/eligibility/anchor review before unrelated ADPs. An initial Estimate does not establish resolved baseline bias, and an undone negative-ADP trial or a restricted converged fit is not completed structural refinement. Original native starts, genuine calibration/composition/symmetry, cumulative fitting, single-use Undo, later reassessment, actual total-width/X/Y convention, conditional shared-isotropic approximations, SC family/F-squared/fittability, privacy and native uncertainty notation remain. No required stage/group order, family, example value, objective target or engine admission is added.

Inspection efficiency means sufficient current representative peaks/Bragg/baseline across the range, expanded to full native data when the question requires it. A completed fit alone is not a reason to stream the full numeric result again. No count/extent quota, data decimation, hidden computation or restriction of full inspection is introduced. The smallest existing global scientific cue points to this same decision owner; it does not add a second recipe. Catalog version/hash bind the exact body.

Inspection volume is the UTF-8 byte size of returned contentItems, not a token count or an isolated latency measurement. Repeated full-range reads can add output without new scientific evidence. Volume alone does not identify which reads are unnecessary or prove that shorter replies improve results. Capacity/retry/model policy, autosave and specimen starts remain separate controls. Source wording requires independent scientific and runtime verification.


### 2026-10-29 — assess total profile components before consuming trial recovery

The refinement-strategy skill owns the scientific decision guidance; bootstrap delivery supplies its complete catalog-verified body. Completed fits, coefficient inspection and ordinary Save/Report do not by themselves establish positive total high-angle Lorentzian widths. The strategy must assess that physical condition without inferring unrelated ADP, uncertainty or UI failures.

The existing total-width/Undo paragraph now makes its decision boundary explicit: assess current total components across the measured reflection/range evidence before another fit consumes the actual Undo opportunity and before finalizing accepted science for Save. Preserve the native Bragg-angle/calibration convention, distinguish total components from coefficient signs and from one another, and state unavailable geometry or assessment honestly. Restore an unacceptable adopted candidate while genuine Undo remains available, or continue only a justified supported alternative/report an incomplete endpoint. Ordinary Save remains permitted for an explicitly incomplete project; no native veto, new schema, scientific calculation, fixed stage, profile family, equality, numerical seed or target statistic is added.

The app's current PD Bragg reader (`app/src/assistant_data.hpp::bragg`) exposes native phase x/h/k/l rows, not the saved reflection sin(theta)/lambda column used by the independent review. The guidance does not claim that missing field is offered, prescribe offset-shifted observed x as Bragg theta, or present unavailable evidence as a successful check. Full native inspection remains available within its actual published scope. Catalog version/digest bind the one updated skill body; no duplicate global strategy paragraph is added. Native fit-diagnostic replies remain raw Controller parameter rows rather than the optional formatted app value/SU pairs.

This is a generic scientific-guidance source change. It does not establish model adherence, physical adequacy, original-control repair or runtime/latency qualification; those require actual observations after publication.


### 2026-10-29 — scientific decision contract, not another accumulated warning

Residual evidence, weak identifiability and post-Save reporting need explicit decision branches. Overlapping evidence/stall/physical/endpoint paragraphs, successful tool status and repeated parameter reads do not by themselves establish an adequate scientific conclusion. The instruction contract makes those choices explicit; its wording still requires independent behavioral verification.

The FIRST strategy1.5.0 starts with a shorter Evidence → Choice → Assessment contract: actual current residual evidence precedes the supported group choice; adoption/uncertainty/physical assessment precedes consuming Undo and the final conclusion. Parameter lists, solver convergence and unavailable diagnostics are not substitutes. An unidentified quantity calls for a physically justified supported comparison OR an explicit limitation/incomplete assessment, not a compulsory equality, background release, extra fit, numerical threshold or specimen recipe. The existing mixed-site modelling paragraph makes the one-site mixed-species case conditional on physical justification; it does not assert that co-location/symmetry requires equal displacements. All unique SC, calibration/composition, eligibility/group, physical-component, single-Undo, research/privacy, source/partial, native-SU and evidence limits are retained in the clause ledger. No QML/backend migration or scientific admission policy is introduced.

The global scientific paragraph is replaced with a concise version of that same decision contract; full configured skill bodies remain injected through the original exact inventory owner. Native run_fit/save_project help distinguishes a trial statistic from a later saved model. Ordinary Save can round/adopt/recalculate, so relevant current parameter and residual/calculation readback must scope final conclusions. Existing model-facing inspect_project/list_parameters expose current parameters and calculation availability; inspect_data exposes current rows. They do not supply a newly recalculated global reduced chi-square/degree-of-freedom API. If no offered fact verifies the saved-model metric, label the old statistic pre-Save/pre-edit; do not invent a metric, silently refit, reopen or invalidate the genuine successful Save. Optional file_value/file_su pairs still are not promised in raw native_fit_diagnostics.

Only instruction/help literals, the existing catalog version/digest and this ADR change. Schemas, capabilities, registration identities, mode/native operations, currentness, receipts, ordinary Save and all production science remain unchanged. Lexical UTF-8/code-point measurements are source size only; no token, actual time saving, model adherence, scientific pass or runtime qualification follows. Source publication and independent runtime verification remain separate.

### Peak evidence and saved-metric attribution (strategy1.5.1)

Off-peak-only slices cannot establish peak alignment or shape, and post-Save parameter/calculation availability does not verify an old trial statistic. The Evidence clause distinguishes peak-containing regions from off-peak baseline evidence anywhere in the range; the global cue states the same distinction. Separate Bragg/single-crystal evidence remains conditional, full native data remain available, and no fixed slice quota, relationship/profile, extra fit, threshold or specimen seed is introduced.

The FIRST endpoint clause and existing global/save_project help distinguish current saved-model evidence from metric verification. Parameter/SU reads, calculation-current/no-error flags and unquantified residual inspection do not establish chi-square/Rwp or unchanged objective. A returned trial statistic remains labelled pre-Save/pre-edit unless an actually offered metric explicitly belongs to the post-Save model. Current residual inspection can still assess the saved state without relabelling that statistic. This creates no current-metric API, invented degrees of freedom, arithmetic formatter, native scientific veto, automatic refit or mandatory reopen. Genuine ordinary commit/path facts and incomplete Save remain valid.

Only these existing instruction/help clauses, their catalog version/digest and this ADR change. Every other strategy paragraph and unique SC, calibration/composition, eligibility, partial/once, Undo, physical-width, weak-identifiability, research/privacy and native-SU contract is retained. Source wording is not evidence of model adherence, scientific acceptance, elapsed-time improvement or runtime qualification. The unrelated original group-click failure retains its completed prefix and separate unresolved diagnosis.

## Native format handling and an essential-fact clarification turn

FIRST global developer guidance and the bundled project/refinement skills use
the native reader's supported format, column and sigma handling instead of
requiring extra confirmation merely for a headerless file. A genuine load failure
or unresolved interpretation ambiguity can require a question; already supplied
facts do not. Missing/conflicting essential probe or wavelength/TOF calibration
is established through current context and small read-only inspection, then asked
promptly in the Assistant sidebar as question cards with options to click. No
subsequent Create, structure/data
import, setup, refinement or Save is treated as independent preparation while
awaiting the answer. This is generic assistant guidance, not a new parser rule,
backend mutation veto, fixed scientific recipe or model-adherence guarantee.
Actual clarification/continuation behavior still requires independent model runs.

A question is never plain text: the guidance asks with the structured flow and
waits for its real answer; where that flow is not offered, the assistant says once
that questions cannot be asked and what is missing, and stops. This does not claim
that arbitrary progress prose is a typed pause or that the model always chooses the right flow.

## Diagnostic feedback and current native profile conventions

Project-assistance1.9.8/refinement-strategy1.5.4 and FIRST global developer guidance
remove contrary public improvement-recommendation instructions. The existing
diagnostics optional typed field is the only offered feedback route; scientific
limitations remain public and missing channels are not invented. Verified native
CW family conventions cite original Crysta source, retain current-family/version
availability and profile-reset checks, and never supply fitted specimen seeds.
The Evidence clause reuses unchanged measurements/sigma/geometry while requiring
fresh current residual/calculation/physical checks. Full inspection remains
available without quotas. Source lexical changes do not establish lower latency,
provider compliance or scientific adequacy; actual model/report behavior remains
unqualified.

## Profile identifiability and prompt same-family recovery

Refinement-strategy1.5.5 and its indexed digest reuse the existing Evidence →
Choice → Assessment/Undo owner. Actual completed-fit pairs are evidence about
that fit, with current-model validity explicitly unknown; large SU is not a
measured correlation, and empty pairs do not prove independence/covariance.
Positive coefficients/widths alone do not establish identifiability. After
rejecting an unacceptable or weakly identified profile trial, assess a restorable
simpler eligible same-family candidate promptly, trial it only when supported and
physically justified, or state the limitation. Preserve total native widths,
ordinary latest-fit Undo, calibration, explicit scope and actual eligibility; no
universal X/Y exclusion, sign-based zero, specimen seed, mandatory family/stage or
new scientific admission veto is introduced. Actual model adherence remains to be
qualified.

## Delegated category planning before flag construction

FIRST global developer guidance, existing set_free help and refinement-strategy
share one planning convention: gather intended eligible members across sites
before constructing flags, complete the chosen category/subset before another,
and avoid atom-major alternation. Native call order, explicit user combined
requests/subsets/flags and exact actual eligibility remain authoritative; no
backend reorder, membership widening or universal scientific order is added.

For initial structural coordinate/ADP introduction under delegated refinement,
assess one new unvalidated block with the other unvalidated block fixed before
adding it. Already accepted useful eligible free groups remain cumulative unless
explicit user/calibration/native-dependence requirements or a stated observed
correlation/confounding/instability diagnostic justify holding them. This concerns
new-group introduction, not a blanket prohibition on cumulative refinement or a
native science policy. Real latest-fit Undo remains separate and does not restore
free flags. Source/guidance delivery is not actual model adherence or proof of an
exclusive cause for the owner's observed atomwise cycling. Existing profile,
residual, calibration, completion, uncertainty and Save contracts remain intact.

## Initial background/profile introduction distinguishes new and accepted groups

Owner H97cf1e0ca requires separate initial background/profile assessment; later
H91ce9d956 clarifies that this introduces one NEW unvalidated block, rather than
automatically fixing accepted background throughout early profile work. Establish
actual baseline evidence first and assess the new block before adding another
unvalidated block. Accepted useful eligible free groups remain cumulative by
default; a stated observed correlation/confounding/instability diagnostic or
explicit user/calibration/native-dependence requirement can justify a restorable
temporary hold. Native automatic-background eligibility and explicit user combined
groups/subsets/order remain controlling; no mandatory all-free background stage,
fixed profile family/sequence/count or backend veto.

Actual latest-fit Undo reverses its whole admitted fit; it does not select only
a failed parameter category. When temporary isolation is justified, holding an
accepted group preserves its current values but cannot selectively restore them
after a joint trial. Use actual latest-adopted Undo and explicitly reconcile flags,
not replay earlier successful work. Original current residual/total-width/
uncertainty/correlation/ordinary Undo/Save contracts remain. Global and refinement
skill delivery are aligned, with source-only/model-adherence qualification still
open. The compact-inspection feature remains a separate source unit.
## Compact numerical inspection: arithmetic owner only

The first compact-inspection unit adds a normal private standard-C++ arithmetic
owner beside FIRST assistant_data. Explicit typed row-space, source mask,
metadata, numeric/optional-cell views and source-row mapping feed exact native
ranges, contiguous partitions, coverage, actual extrema witnesses and scaled
compensated mean/RMS. Its two populations retain independent denominators; a
noncurrent/short mask is unknown, and Bragg has no measurement inclusion mask.
Missing, NaN, positive/negative infinity and genuine zero stay distinct. No
uncertainty formatter, weighting/fit factor, peak finder or physical validator
is added. Caller currentness/units are copied source facts, not established by
arithmetic; actual source-specific capture remains a separate required unit.

The header borrows views only for one synchronous call and returns owned results;
no model, QObject, numeric cache, serializer or persistent snapshot authority.
It validates original exact index/extent law before allocation, keeps first-row
extrema ties and explicit unrepresentable moment outcomes. Allocation failure is
not a partial successful summary. FIRST exact raw inspection remains untouched.
No summary tool schema/routing/help or skill capability is advertised in this
stage. Independent literal C++ characterization must precede materialization and
later original capture/wire/delivery qualification. No source-only efficiency,
scientific adequacy, native width observation or runtime pass is claimed.

## Compact native capture, closed response and actual inspect_data exposure

The coherent feature completes the arithmetic boundary above through FIRST
assistant_data metadata/capture adapters and original native_data_slice. Existing
powder/reflection/Bragg zero-row builders supply unchanged metadata; actual cells
are summarized before raw JSON-null conversion. Powder borrows original captured
native columns and the same member's current calc_status buffer, never a new
exclusion rule or cached chart. SC uses the original published file-order model,
including its actual fitUse flag, with missing/nonfinite distinction and unchanged
frame/current/shape facts. Bragg retains separate phase extents and source mapping.
All original project/member/view/revision/generation/stamp/receipt guards remain.

The optional inspect_data view=summary requires explicit positive partitions;
view=rows or omission retains original exact raw behavior. Every selected native
row contributes to actual coverage/contiguous bins without sampling or truncation.
The fixed data-summary/1 projection retains independent finite/included
populations, counts, units and real extrema witnesses; unknown masks are unknown,
Bragg fit use is inapplicable, and unavailable arithmetic is not fabricated zero.
A current SC file-fit-use projection is distinct from computed-model currentness;
a live fit frame stays non-adopted even if its input inclusion flags are published.
No weighted fit metric, covariance, peak finder or total-component validator is
introduced: physical_components explicitly remains unavailable here. Existing
full raw ranges remain callable, with no row/work quota or silent fallback.

FIRST outgoing closed roles measure/project only declared summary fields. Native
schema/validator, capture routing and concise global/project/refinement guidance
ship together; older raw calls retain their existing meaning. Prefer offered
compact broad evidence and needed exact rows, without skipping current physical/
residual/Save checks or inventing a fixed scientific recipe. All computation is
C++ under the existing synchronous model owner; QML, SDK, persistent caches and
scientific parameters/flags/Undo/selection remain unchanged.

Original capture_pattern still copies raw powder vectors and constructs current
phase/component captures; this change does not claim zero-copy, worker execution,
constant cost, token counts or model/provider latency. Independent arithmetic,
actual-source/currentness/closed-schema/raw-equivalence/capacity and real workflow
qualification remain required; source alone is not scientific or runtime acceptance.

## One readable refinement workflow with explicit evidence limits

FIRST refinement-strategy now starts with a short ordered decision loop: establish
essential facts/wait, inspect sufficient current evidence, introduce the implicated
group cumulatively, assess before spending Undo, then preserve useful work and state the saved
endpoint honestly. Named reference/exception sections in the SAME delivered skill
retain engine conventions, SC, mixed-site/sharing, native eligibility, research,
Save precision/current metrics and diagnostic-feedback contracts. No companion
file loader or new instruction surface is assumed.

The always-delivered global refinement paragraph follows the same loop and owns
its essential safety/decision facts. Repeated global category and fit-Undo clauses
are folded into it; unique FullProf normalization, privacy/input, ordinary-control,
partial/once/current-owner and saving contracts stay in place. Project-assistance
keeps operation/setup/persistence facts and references the common scientific loop;
tool schemas/default raw slice semantics and native computation are unchanged.
The full current free population is inspected, rather than inferred from a tool's
purpose or the listed flag changes: omitted alignment/scale flags remain as they
actually are. Isolating the chosen diagnostic blocks does not invent a globally
fixed remainder or silently change unrelated accepted settings.

Routine broad numerical coverage begins with actually offered native summary,
then exact peak/baseline/Bragg/SC rows for unresolved details. Complete raw arrays
remain explicitly available when requested or scientifically needed; there is no
count quota, data suppression, summary-only adequacy claim or forced fit recipe.
This editorial delta composes ONLY after the complete summary capture/schema/
projection feature, not onto an app without that feature. Summary coverage/moments
cannot assign peaks, establish alignment, validate total widths, supply chi/Rwp or
compute correlations; the genuine physical/scientific assessment remains owed.

Actual unchanged-data reuse and model adherence, captured instruction delivery,
summary currentness/masks/units, raw access and scientific endpoints still require
independent execution. Lexical UTF8 measures describe only this source scope,
not tokens, latency reduction or scientific acceptance. Owner's requested simple
guides do not authorize weakening native operations/permissions or overriding
explicit scientific flags; no procedural QML or policy engine is added.

## Fit guidance branches on actual returned adoption

FIRST global instructions, run_fit help and both bundled guides read the actual
returned status/adopted before describing a candidate as live work. Native
FitReport distinguishes adopted DONE/MAX_ITER/NO_STEP/CANCELLED outcomes from
ERROR/SUPERSEDED/refused attempts. Cancellation may retain an adopted partial
result; a live frame or successful control delivery is not itself adoption.
Unadopted outcomes do not adopt that fit candidate, and SUPERSEDED may reflect a
separate edit: reconcile actual current state rather than assume no change.

The sole latest-adopted fit Undo remains conditional on actual native availability;
a refused/unadopted attempt cannot authorize undoing earlier accepted science.
Convergence/objective do not establish adequacy, and no scientific policy/retry,
new metric, native FitReport change or response reinterpretation is introduced.
Complete compact/raw capture, currentness, user flags, partial effects and prior
scientific exceptions remain unchanged. Source-only correction of the retained
wording contradiction does not establish runtime/model adherence or qualification.

## Cumulative accepted groups versus diagnostic isolation

Owner H91ce9d956 clarifies the FIRST core workflow after actual report12b delivered
refinement1.6.1. Version1.6.2 replaces unconditional accepted-background freezing
in both refinement-strategy step3 and the always-delivered global guidance.
Staged introduction adds and assesses ONE unvalidated group while retaining
accepted useful eligible free groups by default. Separate first background/profile
and coordinate/ADP introductions do not require repeated standalone/freeze passes
for accepted groups. Temporary isolation remains available for explicit scope,
calibration/native dependence or a stated observed correlation/confounding/
instability diagnostic. No mandatory final refit or fixed/free sweep is added.

Actual latest-adopted Undo, explicit flag reconciliation, same-family justified
recovery, current residual/total-width/uncertainty/covariance evidence and native
eligibility remain unchanged. Weak ADPs can still justify a restorable simpler
mixed-site comparison; large SUs are not measured correlations. No specimen seed,
sharing mandate, model-quality threshold, native algorithm or action guard changes.
Ordinary saved-model truth, raw/compact evidence and hidden developer feedback
retain their original owners. Project-assistance and existing tool help already
reference the common contract without unconditional accepted-group freezing;
they need no duplicate editorial rule. Captured source delivery and actual model
adherence require the next independently qualified current-guide run; source alone
is not scientific or runtime acceptance.

## Shared isotropic displacements on mixed sites

The fitting skill uses the ordinary relation tool for species sharing a
crystallographic site, including La/Ba Biso equality. It preserves occupancy and
composition, refits, and checks current evidence instead of leaving an
undetermined pair with only a warning. Distinct displacement models need a user
constraint or a physical justification. Other shared-site, anisotropic and
uncertainty limits remain in the same skill.

The relation control prepares its input under the assistant's edit scope, as the
other follow-up controls do (ADR-0055). The regression appends a complete equality
through the ordinary constraint model during a candidate, then fits it.
Publication observers cannot borrow that operation's permission for Save Copy,
including the older existing-folder route. The ordinary save fence rejects them;
only the private already-admitted staging call continues inside its own save.
Only the report writer can continue an admitted report index update inside that
fence, and staged adoption holds the same publication fence as a direct Save.

## Current GUI targets and documentation lookup

Shown file loads open the original Load menu and cue its From file item. A
measured-data load belongs to the currently selected experiment, not its table
filename. Menu ownership, current project, selected member and original input
checks remain in place. Skills describe Create first, file loads and From web
popups using declared UI targets. Their target check rejects missing controls.

Uncovered questions search the published edi documentation first, with physics
questions starting in its physics section. Bundled skills remain first, current
build facts remain authoritative for controls, and other primary references remain
available. Search queries still exclude private inputs and paths.

An equation or physics model is read first from `project-assistance/physics.md`: the
website's physics pages that hold equations, bundled in one file (about 58 KB) with
each page's address to cite; searching the website for them took minutes. One file keeps
the skill sources' shared 32-file count for selected local skills.
`tools/checks/assistant_physics_pages.py --check`, part of `app-test-skill-targets`,
refuses a bundle that differs from the pages.

## Experiment-type clarification

The existing question-card flow collects missing experiment-type choices before
creation or import. Both setup and fitting guidance require sample form, radiation
probe, beam mode and calibration, and check the remaining type axes against app
capabilities. Questions offer supported choices together and retain supplied facts;
NPD already establishes neutron powder diffraction. Defaults and filenames do not
confirm a radiation type. Single-choice capability limits do not justify applying
that model to incompatible data. A numeric value is asked the same way, its usual values as options beside a free answer.
No option is marked as recommended: these are facts of the measurement (the owner, 2026-11-24).
This extends the existing prerequisite and question-card contract without a new
selector widget or a second source of experiment-type options.

## Estimated-background fitting in a delegated full powder fit

The earlier conditional instruction to revisit background only when residuals
implicate it let an assistant accept a fixed estimate from quiet-point summaries,
then simplify profile terms that were confounded with that baseline. A separate
session could choose the needed trial, so the same strategy did not produce
consistent coverage. The default for delegated full powder fitting now requires
an assessed fit of the actual eligible estimated-background group, retaining
accepted work. It does not change anchor positions, type or measured data.

An estimate is initialization and never an adequate finished background. A full
powder fit requires fitted background intensities/terms and actual assessment.
Explicit user scope/flags, independent fixed calibration and native ineligibility
remain binding, but a restriction preventing fitting an estimate means the full
fit is limited or incomplete. A rejected trial needs diagnosis and a supported
alternative; Undo, default flags, quiet-point summaries and convergence cannot
certify an unfitted estimate. Independently measured fixed calibration remains
distinct from an estimate. Profile restrictions based
on an earlier background are reassessed after that background changes. This
supersedes the earlier residual-only background trigger for this scope, without
prescribing specimen values, a target statistic or a universal first-fit order.
Actual autonomous runs, separate from prompted diagnostic continuations, assess
model adherence; skill text alone is not proof that every model follows it.

## Structural coverage after a rejected subset

A fresh autonomous run fitted the required background but stopped after a failed
Co/O displacement trial with the mixed-site displacement degree of freedom still
untested. The full-fit contract now tracks coverage of each eligible scientific
group, including independent structural sites. A failed subset does not assess
omitted sites; an unresolved category makes the structural fit incomplete.
The shared-site equality is established before its displacement trial by default,
while explicit user scope, calibration, symmetry and justified distinct models
remain binding. This gives the existing shared-site guidance an explicit point
in the workflow instead of waiting for an anticorrelated fit to reveal it.

## Independent GSAS-II project reconstruction

The bundled GSAS intake skill builds on FullProf intake's evidence-first workflow.
Its scoped constant-wavelength neutron recipe teaches reconstruction through ordinary
Edi actions or public APIs and the reverse assembly in GSAS-II. It records acquisition
evidence separately from the parameter mapping, so a phase CIF and readable pattern
alone cannot certify a complete project. The prescribed comparison uses independently
calculated profiles on the same measured grid.

The same skill serves both directions. The reverse workflow starts with a saved Edi
project and does not depend on a selected external file, so the catalog's selected-file
prerequisite becomes conditional guidance for the forward workflow. Existing tool
admission still scopes every read and edit. GSAS-II API examples apply only to an
authorized external runtime. The bundled skill supplies guidance and registers no
new action or executable.
