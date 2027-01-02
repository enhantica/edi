# Assistant panel and conversation history

Status: Accepted
Date: 2026-10-15
Implementation: Partial; terminal-retention/app lifecycle unit pending independent verification
Priority: High

**Amended 2026-11-27 (ADR-0108):** edi assigns `CODEX_HOME` to an empty account home it created for each added ChatGPT account, and never reads or copies what the runtime keeps there; the account card becomes the Account dialog of every provider's accounts. The two `HOME/CODEX_HOME` sentences below read as ADR-0108 §14 states.

The assistant is a Session-owned view model, separate from the currently open ProjectViewModel. It remains available without a project and rebinds the controller whenever the project changes. The controller borrows the existing project and worker; approved edits enter ProjectViewModel's existing apply/preview door (ADR-0020). External edits and manual fit completion invalidate the assistant revision. Queued provider requests are fenced across rebinds. Closing a session detaches before child project destruction.

`app/qml/Components/Assistant*.qml` adopts edi's existing EasyApplication components, theme, font and AppSizes spacing. The owner's shared-sidebar decision supersedes the opposite second-sidebar/popup default: one persistent panel overlays the actual workflow sidebar at its exact bounds/side/width. The app-bar action alone changes session visibility through the device gate. Hiding reveals the retained manual controls without cancelling work. The main chart/content geometry does not change. The previous independent width preference is dormant rather than a second reserved strip; no resize handle or segmented selector is introduced.

The panel shows the provider connection, dynamically offered model/effort, public conversation, exact proposed parameter groups, budgets and improvement tolerances, questions, trial activity and Stop. Approval is an explicit user action bound to the current plan and revision. Text is plain and selectable; model text cannot activate links or invoke edits. The scientific chart remains edi's real chart, not a chat replacement. Actual light/dark, left/right, narrow/wide and keyboard visual acceptance is owed; adding QML files alone does not prove it.

Public conversation and activity use the declared `Limits::ui_history_bytes` and `Limits::ui_messages` ceilings in edi's separate app-local history file, written with owner file permissions. Invalid or oversized loaded history is refused and preserved rather than silently evicted. History never includes credentials or hidden provider reasoning. Prior displayed history is an archive; a new controller does not silently replay it to the provider. Clear conversation resets both the visible archive and the controller conversation while idle. Portable export, retention settings and complete protected cross-platform persistence remain subsequent units.

Prior art: edi's sidebar preferences and AppPreferencesDialog, RowTableModel, app-bar extension seam, ProjectViewModel apply and single-fit undo. No base gui-components fork, alternate style system or production test command is introduced. The native test runner observes the real view model and QML object names defined by the accepted task interface.

The committed app foundation includes the actual outgoing-context disclosure and explicit reconsent, available
model/effort selection, queued project-generation fences, literal untrusted text, and save/report edit invalidation.
`configure_engine` owns one real Session per QML engine; the default production chain remains
Session → AssistantViewModel → ChatGptConnection with production services. Internal native-only dependency
composition supports independent offline hosts without replacing the real VM or altering provider security.

This is unfinished integration on the draft branch, not a verified desktop preview. The VM installs the approved `Hooks::reserve_terminal` for its actual public-message/activity/archive role.
Independent capacity, failure/recovery and current production visual/live verification are still required;
headless absence of the hook does not establish GUI retention. Actual `edi_app` production smoke, visual review
and live provider-owned sign-in/model selection/chat evidence remain owed. No completion claim or follow-up
timer follows this checkpoint; the full import/refinement/Claude/browser scope remains active.

The real VM lease prepares complete known call/start/question rows and a terminal placeholder using the
accepted R4 compact-array formula, both byte and slot ceilings, actual wrapper metadata and full original
arguments. Every append/coalesced extension preserves outstanding holds. Started/settle/quarantine run on
the owner thread without reentering controller/provider; complete terminal T is retained as an object. Failed
file retention returns false before canonical terminal commit and keeps the actual core report/lease/hold.
Quarantine displays bounded failure metadata while retaining terminal capacity. Ordinary Stop preserves
that evidence; explicit Clear/project/account retirement fences queued work and releases its old owner.
State retires its controller/leases before archive/model/services destruction. The model reads canonical
JSON payloads on demand instead of retaining another recursively converted payload archive. Rendering is
queued; it reads the retained canonical state after the callback, and rendering failure cannot erase T.

A separate finite per-request failure-row allowance covers the declared generated-error/identity bounds,
with complete row framing and worst-case escaping. It does not reserve another full scientific terminal.
Failed/incomplete/refused/interrupted requests keep bounded original correlation and a visible explanation
in the same conversation; unsuccessful file writes preserve pending evidence and the prior file until
retention succeeds or the user explicitly clears the owner. Provider replay remains the native contract.
New prompts use the actual command acknowledgement, prewritten QSaveFile staging and queued physical
dispatch fences. Composer clearing observes a new actual user-row ID, never lastError emptiness.
Queued initial/continuation sends recheck live connection, turn and privately captured request identity,
project generation and exact disclosure consent before physical I/O.

Empty reasoning effort means Provider default and stays empty in the saved selection. Official-runtime
thread/settings requests resolve it through the selected model's advertised default; explicit tags use localized
app-owned labels. Incompatible model effort resets visibly to that default; busy setters refuse changes.
The existing canCancel/state/connectionLabel properties include the VM's accepted pending browser sign-in.
Stop uses existing native sign-out/teardown to retire that attempt and its late callbacks; no token getter,
new provider endpoint or alternate dependency route is introduced. This source unit does not establish
full S6 pre-growth/retaining-role closure, cost compliance, imports/refinement/Claude/browser completeness,
actual subscription access, official SDK/task CI or readiness; no follow-up timer follows it.

The connection consent dialog presents a readable summary of the exact current project, parameter/free
counts and diagnostic count. Optional technical details retain the unchanged complete outgoing context.
Sign in with ChatGPT and Approve context name the existing actions explicitly; untrusted project text
remains PlainText. A typed local path is text, not file access: the chooser/drop handle/import unit remains
unimplemented, so no decorative attachment control claims that capability. These QML changes need actual
production visual/interaction verification; source syntax checks are not that evidence.

The consent action label follows the current connected role while open as well as on opening. The
local dialog bounds its width and complete disclosure viewport to the overlay, preserving the themed
header and ordinary standard-button footer outside the scrolling content. Summary and exact technical
context are retained in full and literal text; scrolling changes presentation only. Actual narrow/short,
long-project-name, technical-details and mid-dialog connection-transition exercises remain required.


## Device eligibility and assistant entry

ApplicationInfo captures one bounded browser-device decision during construction, before its CONSTANT
assistantAvailable/assistantUnavailableReason properties are observed by QML. Native desktop stays
eligible without navigator inspection. Eligibility means the computer can open assistant setup, not
that a browser provider connector or subscription is working. Existing connected/catalog/context
consent/currentness and scientific permissions remain authoritative.

The existing Emscripten browser bridge reads only bounded userAgent/platform, maxTouchPoints and optional
userAgentData mobile/platform. Each string is admitted at4096 UTF-16 code units inside JavaScript before
any conversion; no token, network/high-entropy request or persisted fingerprint is involved. Missing,
throwing, malformed, oversized, mobile or contradictory facts refuse. Explicit mobile evidence wins.
Recognized Windows/Linux/ChromeOS computers remain eligible regardless of touch or width. ChromeOS UA
and Linux legacy platform are compatible; Chrome OS/Chromium OS branding is normalized. Macintosh without
an explicit consistent desktop hint requires a supplied0/1 touch fact; high-touch/unknown Macs refuse,
including iPadOS desktop-style identification. This is conservative UI availability, not a security grant.

The toolbar remains visible but disabled with an accessible reason. Its handler, popup visibility and
focus helper consume that same immutable decision. Preferences show only a wrapped literal explanation;
no hover or alternate opening control is required. Enforcing availability never overwrites saved shown/width/side preferences. Thus a
restored true default cannot show a phone panel or reserve chart margins, while eligible computers retain
their prior choice. Narrowness is presentation, not a reason to disable a recognized computer.

The two browser VM messages state only that AI connection is unavailable in this build. No local runtime,
provider authorization, responsive redesign, B/Q lifecycle repair, live chat or device/CI readiness follows.
The reviewed connection dialog and current manual/scientific UI are unchanged. Actual native/browser
entry and accessible-explanation gates plus rendered behavior remain required.


## Shared existing-sidebar composition

Main owns the sole AssistantPanel outside page Loaders and changes only its visual parent. WorkflowPage
exposes the actual existing sidebar container through the readonly QML assistantOverlayHost reference.
Its manual SideBar remains instantiated but hidden/disabled while covered; the host stays enabled for the
assistant sibling and keeps its normal fixed geometry. No pinned base component is edited. Actual objects
carry unique workflow.<page>.sidebarHost/mainContent/manualSidebar names; Home's actual page and fallback
host use workflow.home.mainContent/sidebarHost. The fallback uses the same preferred side and normal
sidebar width between app/status bars, without navigation/project creation or main margins.

A local opaque pointer/wheel shield prevents background pass-through; Home keyboard focus behind the
covered strip returns to the composer without disabling the entire main page. The app-bar control and
close remain reachable while busy. Focus restoration checks actual visibility/enabled lifetime, and
reparenting restores an existing chat focus target instead of rebuilding content. Preferences dialogs
retain their focus until closed. No hide/show path invokes cancellation, Clear or provider actions.

Transcript following is local to the existing ListView. Actual newly admitted user rows resume tail
following; streamed/coalesced text follows only while that mode remains active. Reading older content
turns following off; explicit return to the end resumes it. Hide/reparent retains the same ListView,
composer, selections, draft and actual VM/history rather than forcing the end. Populated actual scrolling,
focus/input isolation, both sides and Home/workflow geometry need independent runtime gates and actual
running-app captures. No generated mockup is visual authority or a claim of provider/scientific success.


## App-bar-only nonmodal Popup clarification

Owner99d50f selects one Qt Quick Controls Popup with NoAutoClose, Popup.Item, no modal surface/dimming,
zero content padding and the actual sidebar host size. Its Item content retains assistant.panel identity;
the wrapper is assistant.popup. Normal existing edi palette/widgets remain unchanged. Outside interaction
and Escape do not close it. The app-bar button alone toggles requested visibility, including its normal
keyboard activation; remove the old shortcut, separate close and Preferences checkbox. Preferences retain
a readonly eligibility explanation. Session visibility starts false and is no longer aliased to the old
persisted shown key; reset of unrelated preferences does not open or close chat. Dormant stored width and
unrelated settings are preserved. No separate native OS window or new segmented selector is introduced.

The Popup and content remain Main-owned outside page Loaders; the actual host is its positioning parent.
Manual subtrees remain instantiated/hidden/disabled siblings, not disabled hosts. Popup closure restores
an actual valid focus target or app-bar opener; Qt's automatic dismissal never becomes a cancellation.
Draft/history/scientific state remain independent of visibility. Home is reachable without project creation.
Actual desktop geometry/input/keyboard/scroll/busy/device exercises and captures remain owed; compiling
or constructing a Popup alone does not establish ready chat, live provider access, CI or SDK qualification.


## Observed Classic ChatGPT interior, edi controls

The visual comparison uses actual official Classic macOS reference captures, not generated mockups or a
claim about the newest unified app. A rounded existing-theme composer contains the actual model/effort
choices and Send/Stop toolbar; the existing connection control stays honest about the disconnected state.
Unimplemented attachment actions are absent. Existing submit acknowledgement, model/effort/default/busy,
cancellation and literal/selectable text paths are retained. User text has a restrained right-aligned
bubble; public assistant text is plain, without a copied logo or invented rich-content capability.

Comparison A is the committed pre-interior layout; B is compact; C temporarily increases writing space
using an explicit local QML patch. Normal native dependency rebuilds and actual-window captures identify
every source/artifact/draft state, then restore only the owned variant patch. No runtime option framework,
mock VM, fabricated conversation or live provider/scientific success is part of this visual comparison.


## Popup keyboard, focus ownership and retained text selection

Standard KeyNavigation edges connect the existing popup controls to the sole existing app-bar toggle;
no key gesture hides the popup directly. Composer/editor traversal exits even when intervening controls
are disabled. Retained workflow pages are input-disabled while noncurrent, without destroying their
loaders or manual state. Rehost and close focus restoration validates the current page, actual sidebar
host, project and popup epoch; a synchronous safe opener focus precedes Qt's own popup exit restoration.
Home focus eligibility observes complete target/ancestor/strip geometry: wholly covered controls yield
focus to chat, while partially exposed controls retain their outside usability under the local pointer
shield. The page is never disabled globally. Draft/message/details text retains selection; deliberate
composer focus restores a still-current selection, without reinstating selection across changed text.
Actual keyboard, geometry and selection gates must exercise these mechanics; source does not establish
macOS, populated-history or busy-path qualification by itself.


Normal transcript bodies expose localized You/Assistant/Activity identity with their accessible static
text name, retaining the selected unboxed/bubble appearance. The compact effort's full explanation
uses an actual existing styled ToolTip on hover or keyboard focus, respecting the shared tooltip
preference; setting attached text alone is not considered visible explanation delivery.


## Owner-selected short composer and shared selector surface

The owner's actual reference photograph selects the lower-toolbar arrangement with a short initial
entry, growing with actual text to the existing finite scroll limit. Model and effort selectors measure
their real display content and share the rounded composer surface rather than separate filled boxes;
normal keyboard focus retains its visible border, tooltip and accessible name. Send/Stop stays at the
right. The actual selected manual-sidebar host is unchanged, and Right/light before/open/after captures
must compare that same rectangle and scientific workspace. File selection is a separate functional
boundary: no enabled decorative plus button or implied upload is added by this presentation change.


## Sidebar header and confined slide lifecycle

The Assistant label uses the actual manual tab-bar height and left inset. Its existing connection
button is a compact Sign in/account label beside Clear, opening the same consent/connection dialog;
the full actual account remains accessible while the visual label elides. Actual sign-out and
connecting/error behavior remain, without a separate full-width connection row or persistent
introductory paragraph. No file picker capability is implied by this presentation unit.

One persistent sheet slides within a fixed, clipped sidebar-sized Popup viewport using the shared
translation duration/easing. Neither the host nor scientific main geometry moves. A fixed local input
shield covers the strip throughout enter/exit; retained manual controls remain hidden and disabled
until the Popup is actually closed. Closing moves focus to the existing app-bar toggle immediately;
only actual close restores a still-current page/host/project/epoch target. A closing sheet does not
receive deferred composer focus, and rapid reversals keep the same conversation and selection tree.
Actual intermediate-frame confinement and interrupted transitions require runtime observation; these
source mechanics alone do not establish device, accessibility, provider or full-task readiness.


## Header navigation after compact connection placement

The app-bar Tab entry now starts with the actual Sign in/account button, followed by conditional
visible/enabled Sign out and then Clear. Explicit reverse edges include the same header actions; the
existing later children/composer/sole app-bar toggle routes remain. Moving the controls does not make
keyboard reachability implicit. The bundled Font Awesome robot replaces the old chat-bubbles glyph
on that same app-bar control, without changing its accessible name, identity, device gate or action.

This corrects review46 HDR1; the independent baseline proved a forward Sign in omission while its
reverse case already passed. Existing source63 motion and host ownership remain unchanged. Actual
connected/connecting and platform/focus cases still need their own reached runtime evidence.


## First real desktop selected-file intake

The actual lower-left plus begins the VM's one-shot initiating capability before opening the existing
native FileDialog. Accept/reject and file-drop carry that exact original capability; no completion
mints authority. Clear/rebind, manual revision, Stop, account/connection retirement and teardown fence
pending intake before receiver cleanup. Disconnected/Home selection is permitted without provider I/O.

Native reads use actual regular-file handles, admit declared count/file/aggregate bounds before vector
growth, read bounded chunks and refuse changed/incomplete reads atomically. Only the Controller owns
admitted bytes. The VM retains bounded descriptors, publishes actual rows/removal and clears prior
scope consent. A successful core admission remains acknowledged if row delivery later fails: its exact
descriptor is retained and sending is blocked while presentation recovers, rather than silently treating
admitted files as a preflight refusal. No selected bytes enter saved project/history implicitly.

Disclosure names the actual selected files and permits bounded read_selected_file outcomes under the
same request/account/project/collection/currentness and complete history limits. No provider upload,
path permission, converter, project creation or fit is implied. Browser action/drop stays disabled until
its shared bounded WebFiles pipeline and genuine File transfer are implemented and independently
qualified. Both computer-browser and scientific import/skills scope remain owed; desktop method tests
alone do not prove a genuine OS chooser gesture, Windows/Mac or a live subscription tool turn.


**A file by its name, and a failure shown as one (the owner, 2026-12-20).** A tool's `file_id` is the attached file's
id or its name: a model that dropped characters of an id gave the file up three times. A `file_id` that matches
neither is refused naming the attached files, by name and id, to choose from. Attaching a file already attached says
so in plain words, "<name> is already attached.", in the panel and to a tool. A folded run of steps shows the
failure's icon alone when a step's tool answered with a failure (`success` false), never a tick. The project skill (1.10.16) reads a data file's header and title lines before asking what they state, and does every part of a request it can, saying which part it could not.

## Explicit effort, remembered choices and sidebar scroll indicators

Owner94ffecaa5 makes the compact effort selector explicit and reuses the FIRST manual-sidebar indicator: pinned EasyApplication SideBarColumn attaches EaElements.ScrollBar with AsNeeded and interactive false. Chat, draft/file overflow, plan and disclosure retain their existing complete contents, reading/tail logic and selection; only the actual shared indicator/settings replace the bare defaults.

The VM uses the existing configured settings_file_path()/QSettings Ini store and store_settings_now() browser flush, matching ProjectViewModel's application preference boundary. No configured path means no storage access or personal/default fallback. One QStringList model/effort pair at Assistant/Providers/chatgpt/selection binds the last actual user choice to this provider, independent of opaque connection/account IDs; another provider needs its own explicit adapter identity. Restore only from a current available catalog and while no operation is active. Sign-out, transient empty catalogs, Clear/project rebind and automatic unavailable-value/default fallbacks never overwrite the saved user pair. Missing/unavailable choices remain truthful and may be restored once supported; explicit user selection replaces the pair. A local sync failure reports that the current choice was not saved, without inferring provider success or sending a request. This extends existing setters rather than adding a public settings service/API.

Original SAMPLE messages for visual inspection are fixtures in an isolated task-owned history.json, rendered by the actual history/AssistantMessage route. They are visibly marked SAMPLE and do not represent an account/provider/scientific outcome. Usage metrics and user-message arrows from owner221a76dac are a separate unfinished private continuation; this candidate does not pretend to supply them.


### Preference read recovery, local navigation and honest usage

PREF1 private review71 identifies a failed load cached as completed. The load boundary now binds/clears old-store association before preparation, checks sync/contains/value status before absence or acceptance, and marks completion only after a successful validated read or confirmed absence/rejection. Access/preparation failures remain retryable on the same path; saved user choice is not replaced by the automatic catalog fallback. This is a correction within the existing configured store, not a new API or permanent-memory guarantee.

Owner221/a8d/e41 add previous/next actual-user-message chevrons above the composer, with actual row IDs/kinds/order and ListView boundary positioning, disabled ends, preserved selection/draft and explicit reading cursor. The larger blue straight-arrow Send and same-place white-square Stop retain existing admission/busy/cancel logic; follow-up steering while busy remains unimplemented pending its real provider lifecycle contract. Owner6f02 makes the same Clear action a compact header text button with its existing full accessible meaning. Usage is a neutral unavailable ring/details dialog until a separately reviewed real account-bound metric exists; no percent, elapsed fill, token estimate or provider request is fabricated.

The native URL DropArea moves from the nested composer to ONE visible/current chat-body boundary including messages and composer. It captures the original accepted VM capability before reading/admitting the dropped URLs. Ordinary text drops remain with existing text editors; hidden/exiting/device-ineligible/browser chat admits nothing. No native directory/browser-transfer/import permission or new public interface is introduced.


### Preference-owned diagnostic recovery and resting navigation circles

PREF2 separates the existing local preference/selection diagnostic from unrelated operation/provider/scientific/storage errors inside the VM. The existing lastError property presents an operation error first, then the local preference diagnostic; no new public error service/API or string-equality ownership guess is introduced. Confirmed read/absence recovery, restored supported saved choices and successful explicit saves (including same-value retries) retire only their owned diagnostic. A valid explicit choice replaces an invalid/unavailable selection warning; failed read/save remains visible as appropriate. A restored in-memory choice does not pretend a still-failed store read recovered. Native/provider/fit failures remain untouched. This extends existing configured-store/notify/getter paths.

The two small neutral navigation buttons retain visible circular backings at rest using the existing content-background/hover/focus colours and ToolButton dimensions. Icons, IDs, actual user-boundary logic, disabled ends, selection/tail behavior and the larger primary composer action remain unchanged. No selector background, widget fork, new action or additional opener is added.


### Owner-revised composer hierarchy

Ownerbef37ebaa replaces the blue primary with theme-bound black/white Send/Stop and contrasting icons. Disabled admission stays disabled and visibly subdued. The smaller normal secondary user-boundary buttons now follow the primary inside the same composer toolbar; the existing ListView owns navigation and passes only internal QML availability/signals. Compact flat selectors share the remaining toolbar width. A conversation/composer divider, spaced existing header actions and smaller usage glyph preserve the actual sidebar geometry and hit target. No new provider capability or C++ interface is introduced.

Ownerd03c7aff4 uses Effort as the disconnected/undiscovered placeholder, then the genuine current catalog choice (Low, High, etc.). The canonical empty choice reads Auto and explains that the provider chooses; no inferred level, settings/wire mutation or guessed connected state is introduced.


### Cause-specific preference persistence recovery

PREF3 keeps an unsuccessful explicit write separate from read/selection diagnostics inside the existing VM. Reading an older pair, confirmed absence or restoring an available in-memory choice cannot acknowledge that a newer explicit choice was persisted. Only a successful explicit write through the existing sync/flush path, or retirement of that configured store's ownership, clears its save cause. Same-value retries and pre-staging/sync/flush exceptions use that same boundary. Existing unrelated operation errors retain priority; no public error/settings interface is added.


### Final owner composer order and uniform actions

Ownerda4acf953 supersedes the preceding primary/navigation arrangement: plus, flat selectors, Previous/Next, then rightmost Send/Stop. All composer actions derive their circular size from the actual plus control; wider current-style gaps and remaining selector width preserve a compact toolbar. Owner0c5b2b16e subsequently clarifies Send state: enabled remains black in light mode/white in dark mode with a contrasting icon; disabled Send uses the existing themeBackgroundDisabled gray. Actual admission state and subdued disabled icon remain honest. Stop keeps its contrasting active cancellation treatment. Keyboard links follow the same actual order, skip disabled ends and return to the sole appbar toggle. The usage inner ring is modestly larger than the immediately preceding version while its full hit target remains unchanged. No provider, admission, cancellation, settings or public API changes.

### Explicit workflow guidance

The VM's read-only skills rows and selectedSkill are derived from the current core catalog/context. The idle selectSkill wrapper uses the existing trusted command boundary and invalidates context consent. A compact workflow link above the transcript opens the existing AppDialog with exact bundled PlainText content, version and prerequisite status; no hidden filename inference or additional execution door is added. The connection disclosure names the selected workflow and included structure/dataset/relation metadata before approval. Resource/row/context wrappers retain existing caps.

Ownerb9df68548 refines disabled Send to the exact existing navigation ToolButton backgroundColor()/foregroundColor() behavior, with ordinary opacity instead of an additional primary fade. Enabled primary contrast and all real admission/cancellation semantics remain unchanged.


### Desktop trial: actual Send approval and sidebar theme integration

Owner12c7da698 and59882d61b extend the existing native desktop path. Idle Send or Enter with changed context opens the SAME outgoing-context dialog, retains the exact draft and captures the disclosed context. Only genuine approval followed by current connected/unchanged-context/model/effort/draft checks can resume that explicit submit once; cancellation, hidden panel or changed owner/selection/context retires that intent. The VM remains the final consent/admission fence; neither opening the dialog nor sign-in alone fabricates a sent user row. This does not yet implement busy follow-up admission.

Home closes the actual sliding sheet and disables its existing robot opener, preserving requested visibility for return to a workflow. Current workflow manual controls remain rendered at their real theme colours beneath the sheet instead of fading through a visibility animation. The local pointer/wheel shield and current-strip geometry/focus guard still exclude covered input through actual exit; retained offscreen pages keep their existing disabled ownership. A safe current app tab receives fallback focus when the robot is unavailable. The scientific main view does not move.

The sheet uses one main-facing vertical boundary rather than doubled outer top/bottom borders. Text selection uses the FIRST EasyApplication field's themeAccent/themeBackground colours across draft, response, details and workflow content. Model/effort popup widths measure the actual offered labels and fit the window, leaving compact flat closed selectors; keyboard focus uses the existing neutral appBarComboBoxBorder instead of a custom red highlight. The unavailable usage ring is 1.5 times its preceding visible glyph, with the same actual hit target and no invented metrics.

DT1 observes that equal context is not equal conversation ownership. The app-local conversationRetired signal fires at the start of the existing VM bind boundary (including public Clear/same-null rebind), before fallible preparation. The panel retires deferred submit immediately; only a fresh explicit submit may follow replacement. Ordinary same-context approval notifications are still valid and do not trigger this signal. No conversation token/getter or provider/core interface is added.


### Passive Markdown presentation of assistant prose

Owner0c48dbab5 extends the existing reply TextEdit, not canonical history. An app-only AssistantMarkdown helper installs a Qt QTextDocument on that same editor and invokes the built-in Markdown parser with MarkdownNoHTML. User/error/activity text uses setPlainText. Original row.text, history/request bytes and accessible role identity remain unchanged; selection/scroll use the existing control and EasyApplication colours. No HTML serialization, regex sanitizer or second Markdown parser is added. A message that holds more than 8192 characters in a row without a possible line break wraps anywhere, as Qt's search for one grows with the square of their number; its text stays as it is. The message field, the project's description and every `MultiLineField` do the same while they hold such a run.

The document overrides loadResource without calling base and returns a valid empty resource, preventing both Qt's default local/data/parent loader and resource-provider fallback. Parsed image objects become literal alternative text, so no automatic media fetch occurs. Links have no opening action. The document is owned by the actual QQuickTextDocument editor wrapper, matching Qt6.11 caller-ownership semantics through delegate/helper lifetime. This is passive rendering only, with ordinary resource/selection/large-content/device runtime qualification still required.


### Final compact desktop presentation

Owner8746ea392 keeps the current compact composer and equal circular actions while increasing its inner text/toolbar inset slightly. The history divider spans the actual sidebar width. Previous/Next highlights only the real user row identified by the existing jumpedUserId cursor; ordinary scrolling and a new user admission clear that cursor through the existing list behavior. Supported platforms no longer repeat the appbar-button instruction in Preferences; unsupported-device explanation remains visible. No conversation, consent or provider authority changes.


### Generic official-runtime native prototype

The default native AssistantViewModel now uses the app-internal CodexAgent QProcess/JSONL transport. The existing injected NativeDependencies constructor remains a diagnostic compatibility door for the restricted adapter, with no automatic production fallback. WASM remains explicitly unavailable. The runtime owns its normal managed account/profile; Edi never reads/copies auth/config or assigns HOME; `CODEX_HOME` is set only for an added account (ADR-0108 section 8). Actual initialization/account/model/skill/thread readbacks precede input. Effective cwd, workspace-write sandbox, no network, excluded temporary roots, approval policy/reviewer and OpenAI provider must match admission; broader command/file approvals are declined visibly. Inherited runtime extensions are not claimed confined by the shell boundary.

Selected inputs are retained as immutable app-owned snapshots, then copied beside an optional saved project into a unique workspace. Clear/replacement/manual edits revoke process and pending scope before cleanup. Owned working copies remain recoverable but no scientific result is adopted into the open project. All bundled skills and companion references are resources materialized in `.agents/skills`; actual enabled discovery is verified. The optional catalogue inspects complete content, not exclusive workflow routing. New valid packaged skill files need no per-skill C++ or QML registration.

Original runtime request/thread/turn/item IDs govern replies, questions, steering and Stop. Busy input uses turn/steer without model/effort overrides. Admission is persisted before physical write, acknowledgement never means completed work, and uncertain input is retained rather than blindly replayed. Runtime command/file originals are bounded and displayed as activity; only a genuine matching terminal settles assistant output. One-shot server requests retain literal IDs and unknown requests receive explicit errors. Exact public Limits bound JSONL assembly/depth/wire/events, pending requests, items, archives and deadlines. Overflow/process loss fences continuation before bounded diagnostics; no allocator or external process memory guarantee is implied.

The existing app-with-crysta command builds bindings through the compatible default environment into build/app-python against the same local prefix, and exports the actual extension directory/app Python to runtime children. The app Qt graph keeps bindings off. This reuses the current Python/CLI surface rather than adding workflow chatbot tools; scientific recipes, engine results, accepted-best restoration and safe current-owner publication still require their actual separate qualification.


### Generic prototype authority and operation-role recovery

Nonadmitted input failures (text/preparation/record/pending/write-queue capacity or a not-yet-known turn ID) preserve the active request and draft. Admission is persisted before a physical input write; only admitted uncertain delivery or an actual active transport/output failure fences the process. Account replacement/expiry/logout revokes the ready predicate and all question/acknowledgement authority synchronously, with pending rows interrupted before reconnect. A reconnect always stages a new current snapshot; modified old workspaces remain separate recovery artifacts.

Steer acknowledgements must supply the actual expected turn ID. Events use their method's actual required thread/turn/item binding. Final item type/original lifecycle is immutable, deltas cannot extend finalized text, and enclosing turn completion cannot fabricate an unfinished tool's final outcome. Questions use an opaque frontend intent ID bound to the original runtime question/request/thread/turn/item and consume once. Unknown/duplicate/stale notifications are not progress. Wire/event roles reset only for a new operation after genuine settlement; raw paginated catalogue results are bounded before normalization. Auto effort sends the model catalogue's actual supported default explicitly each new turn, resetting a sticky previous override without guessing null semantics. Busy steer carries no selection override.

The existing local-prefix core producer honors positive CMAKE_BUILD_PARALLEL_LEVEL (bounded fallback), and the owner's developer command ensures its declared compatible default environment through the normal frozen setup. Development qualification uses only existing environments and the owned SDK, never a global runtime install or provider/profile action.


### Bundled official runtime, owner53138596a

Developer acquisition is owned by the Pixi assistant-runtime task (see the later canonical provisioning decision); native CMake consumes its already provisioned complete official app-server package for the declared Linux x86_64/macOS arm64 targets. Public release SHA256, exact layout/version/target/variant, required regular executable members and preserved modes are checked before staging. The source and installed app retain the complete resource layout and matching licence/notice material. Normal build and install verify every staged member hash before exposing it. Missing/corrupt packages fail acquisition/build/install, without silently falling back to PATH or global installers. Other platform packages require their own pinned/qualified target entry before a native build can succeed.

The dedicated entrypoint receives --listen directly, not the full CLI's app-server subcommand. Build-tree and relocated-install resolution are explicit and deterministic. EDI_CODEX_DEVELOPMENT_EXECUTABLE is an explicit offline/developer composition: an absolute existing executable implementing that same dedicated protocol entrypoint, with invalid overrides refused and no fallback. Ordinary users set nothing. The optional bundled zsh-fork feature is disabled with the supported per-launch feature override so inherited opt-in cannot select its higher-minimum helper on older supported macOS. Upstream executables/signatures/entitlements remain intact; no profile, HOME or credential-store redirection occurs; `CODEX_HOME` is set only for an added account (ADR-0108 section 8). Actual Mac outer-distribution signing and user-managed login remain separate witnesses.


### Generic final-item and progress siblings

A successful enclosing turn never completes retained partial assistant text or tool activity. Genuine item/completed originals or matching successful final snapshots supply final evidence. Status-bearing command/file/MCP/dynamic/collaborative items validate their actual supported final statuses; interrupted/failed snapshots retain unfinished activity and actual enclosing failure without inventing completion. Final originals cannot be changed by a later snapshot. User-input and private-reasoning rows remain distinct from public completed outcomes.

Idle tracking admits method-specific current command output, plan deltas/changed plan snapshots, reasoning deltas/new summary parts and a newly presented current question. It does not display private reasoning, refresh for unknown/unchanged metadata or treat identical append-delta bytes as a duplicated snapshot. Retained progress metadata shares the existing stream capacity. Repeated Stop/logout are idempotent while pending; deadline changes preserve the earliest owned total/revoke deadline rather than extending it. No public cap, API, new agent loop or automatic scientific adoption is introduced.


### Immutable runtime publication and staging-to-install predicates

A complete digest-verified official package plus the owned legal-resource bytes determines a new immutable publication directory. Configure never deletes or overwrites a published identity: an unchanged valid tree is reused; a damaged existing identity refuses; a new complete staging tree is renamed only into an absent identity. Prior generated checks and running consumers therefore keep their original resource paths across configure, failure, interruption and a later legal-resource revision. The acquisition lock still excludes writers; readers need no new lifecycle service.

Configure, normal-build and install verification all require every retained member to remain a regular nonlink file with its expected bytes. Server, code-mode host, rg, packaged zsh and Linux bwrap must additionally remain executable at each boundary. Metadata/legal resources have no executable requirement. Signed upstream bytes and mode-preserving installation remain unchanged; this is not a Mac signing, live-login or full distribution qualification.

Generated verifier scripts also carry the immutable publication identity and are reused without rewrite. New app headers are configured only after the candidate tree is published and checked; old generated readers never point into unpublished staging.


### Remaining progress, human-retirement and deadline siblings

The pinned item/mcpToolCall/progress notification renews idle only for a bound current unfinished MCP original and a nonempty message within the existing encoded message bound. The transport already charges wire/event/record capacity; Edi does not retain or publish another progress-text copy. Unknown/stale traffic and empty messages remain inert.

Stop revokes human completion synchronously as it begins bounded interrupt settlement: retire the visible/queued question identity, fence public answer callbacks and reject new server human-completion requests while revoke is pending. Terminal/error/request-resolution traffic remains admitted at its existing owner. No invented question result is sent, and repeated Stop/logout do not extend the deadline.

Operation transitions recheck inclusive total/idle expiry and monotonic order at the actual new-role clock sample. A finite exhausted budget fails before subtraction/assignment; it never becomes the zero value reserved for an absent deadline. This applies to control/inference/revoke transitions without a new clock API or timeout increase.


### Stable full-context data input and exact request nonadmission

Pinned0.162.1 rejects additionalContext without experimentalApi; enabling it would promote application fragments to developer role and independently middle-truncate both fragment kinds at1000 tokens. Edi therefore uses the existing stable UserInput::Text array: first the exact user draft, then a separately marked EDI_APPROVED_CONTEXT_DATA_V1 text containing the complete approved context. Fixed app-owned developer instructions identify that second input as project/file DATA. No experimental context field/opt-in, untrusted-content developer role, silent truncation or advertised capacity reduction remains. Both new turns and admitted steers use current approved context. Existing complete request/context/retained-item/history bounds still apply; clientUserMessageId maps only to the exact public draft row, and provider user-item echoes do not replace or duplicate it.

A well-formed owned RPC error retains actual method and bounded integer code with an app-owned known cause; opaque message/data/stderr, echoed inputs, credentials, paths and reasoning are never displayed. Only -32600 together with exact pinned pre-dispatch context-gate or NotSubmitted steer reasons, including the original expected-turn mismatch shape, proves nonadmission. It settles only that retained input/maps; an idle start settles its operation while a refused steer preserves the original active turn, Stop and deadline. No automatic replay or invented turn occurs. Numeric categories alone, unknown/internal/auth/handshake errors, stale bindings, EOF, uncertain acknowledgement and history retention failure preserve the existing authority fence and do not assert that credentials were lost.

One full-width assistant bottom separator uses existing app-border theme color/thickness inside the clipped sidebar strip, preserving main/status-bar geometry and appbar-only visibility.


### Pending steer refusal after the original terminal

Each existing pending steer correlation retains its original thread/expected-turn pair plus one local terminal-retained bit. The bit is set only after that exact thread/turn's completed, interrupted or failed original terminal has passed full validation and durable outcome publication. It does not claim that the pending follow-up executed. The bounded pending-RPC map owns this evidence; account/project/Clear/reconnect failure and retirement clear it with the existing request maps.

An exact previously qualified pre-admission steer refusal can therefore settle only its own retained follow-up even after the original active turn was cleared. It still requires the literal owned response ID, original expected turn, current authenticated thread, actual pending row and nonretiring/nonrevoking authority. A subsequent same-owner turn does not erase the old pending receipt or get cancelled by its refusal. Unknown errors, absent/foreign correlation, changed thread/owner, Stop/account retirement, malformed terminal, failed outcome retention and uncertain delivery preserve the existing fences. No busy check is globally removed, no numeric category alone grants recovery, and no automatic replay/new turn or result is invented.


### Compact literal command activity (owner live trial)

Only activity rows whose retained original is `commandExecution` use a compact,
checkable existing EasyApplication Button. The caption reports Running/Ran plus
actual status and available numeric exit code; it does not infer a semantic file
operation or scientific success from shell text. Real refusals without that
original type keep their complete human explanation. User/error text stays
literal and assistant prose retains passive Markdown.

Expansion exposes complete admitted command, cwd and available aggregated output
as separate labelled, selectable PlainText fields. Empty and unavailable output
are distinct. A bounded scrolling viewport wraps long content; bytes are not
truncated, independently summarized or accumulated. Technical JSON is secondary
and formatted only while its own disclosure is open. Canonical VM text/payload,
IDs/status, history/retention budgets and all execution/approval semantics stay
unchanged. Disclosure grants no authority and never runs/retries a command.

The Panel passes the actual public row ID. ID changes and ListView pooled/reused
signals reset expansion, literal selection and detail scrolling so a recycled
row cannot inherit another activity's disclosure. Actual disclosure press stops
outer tail following before the height changes; no forced tail reposition is
performed while a reader inspects details. Existing draft/selection/theme/main
geometry remain unchanged. Actual narrow/light/dark/reuse/keyboard and tail
qualification is still required; this source unit does not establish a saved
artifact handoff, fit/conversion result or full scientific completion.


ACT1 lifecycle fidelity: the compact caption reads BOTH the retained original
item and the normalized public row status. An unfinished original is called
Running only while its public activity is also in_progress. Interrupted/failed,
refused or completed enclosing activity with no matching settled command outcome
is explicitly unconfirmed; it never acquires an invented exit/completion from
that host lifecycle. A genuinely matching settled original/public status retains
its actual command status and available exit code. All original fields remain
available unchanged in disclosure. This same presentation rule covers Stop,
transport/deadline retirement, sign-out/workspace retirement and archived reload;
no event emitter or protocol authority is changed.


## Compact controls and readable activity

Keep the existing popup, manual workspace geometry and sole appbar opener. Secondary composer actions use three quarters of the prior actual tool-button size; plus/navigation are transparent with ordinary visible theme focus, while Send/Stop retain their distinct primary colors and actual enabled semantics. Skills moves to the existing header. Model/effort popups map their anchors into the assistant viewport, bound both dimensions there and wrap item labels. Close choices on hide, side or width changes. Top/bottom strokes overlay the existing appbar/statusbar separator coordinates; never add a neighbouring stroke.

Retained typed activity is muted and expandable. Command categories come only from agreeing supported commandActions, never shell text. Public normalized retirement remains authoritative when an original command is still inProgress: show an unconfirmed command outcome and the actual enclosing interruption/failure, not a fake command exit. Real exit/status/output and immutable payload remain inside literal details. Other recognized event kinds follow the same compact disclosure; unrecognized refusals and questions remain visible. Delegate reuse collapses disclosure; expansion retains the existing reader/tail rules.

A subtle working cue requires actual agent_active, a shown panel and no pending question/plan; canCancel alone is not execution evidence. The existing shared translation duration controls its animation. No new motion preference or numerical progress is invented. Passive Markdown keeps Qt MarkdownNoHTML and the no-resource document; only presentation margins, indentation, wrap behavior and theme anchor color change. No source text, hidden break characters, automatic URL opening or fetch is introduced. Long code/path/table rendering and popup confinement require actual Qt witnesses before a visual claim.


## Native created-result handoff and fresh Save As

Prior art: `Session::open/replaceProject/saveAs`, the managed Codex facade's stable text inputs/owned RPC and retained-turn settlement, and the existing native `FolderDialog`. The first result unit does not add an agent tool or a shell grant. Each eligible empty-Session input discloses app-owned `EDI_RESULT_HANDOFF_V1` nonce/receipt metadata in a separate ordinary text input; exact user draft and approved context data remain separate and unchanged. A receipt only qualifies after the matching acknowledged input, successful complete durable turn settlement, no pending input/question/revoke, and unchanged owner/generation/thread/turn. Stop, Clear, logout/account change, protocol/retention failure and arbitrary rebind revoke it. A refused follow-up retires only its own receipt intent; it cannot invalidate or promote another input.

The host captures the exact bounded fixed-layout native files with descriptor-relative no-follow reads, byte counts and SHA256, complete represented-entry/alias closure, and original source identity rechecks. The copied lease is outside the runtime's writable working copy. The real core loader and declared-mode check precede ProjectViewModel construction. Unsupported external scan/report dependencies refuse. Only the same still-empty Session is automatically replaced; existing-project/save-back/dirty merge is deferred. Captured files outlive the displayed reader. This is saved-project validation, not scientific convergence or conversion proof.

A controlled settled rebind preserves the actual managed runtime/account/model catalogue, draft and archived conversation while retiring the old workspace/thread/call/question/context authority. A later request requires ordinary fresh context approval and an independently staged/validated new thread; no credentials are copied or sign-in fabricated. Normal rebind and retirement retain their existing fail-closed behavior. During fresh thread preparation, a draft remains in the composer; no unacknowledged request is invented or replayed.

Adopted results require fresh Save As. The existing native parent picker is followed by an existing-style leaf-name dialog. `beginSaveAs`, `completeSaveAs`, and `cancelSaveAs` serve those real asynchronous controls with one initiating project/QPointer, owner epoch, WorkStamps, lease and one-shot token. The ordinary native Save As picker receives the same initiating-owner protection. Browser behavior is unchanged and this host publisher is unavailable there.

First export copies the exact already bounded, hash-sealed native artifact; it does not invoke `project_edi_files` or an unbounded ScratchSave and call it pre-growth validation. The real loader must leave scientific inputs unchanged during host cache construction. Save As refuses any intervening model edit/WorkStamps change: export this first created result before editing it. Edited-result export needs an actual bounded writer seam and remains deferred. After a successful fresh export, ordinary manual project Save retains its established behavior.

The host copies those exact bytes descriptor-relatively into a staging folder inside the pinned chosen parent, verifies/reopens the independent local copy through its retained descriptor, then rechecks current owner and destination identities. Linux uses `renameat2(RENAME_NOREPLACE)`; macOS uses `renameatx_np(RENAME_EXCL)`; a file system without that rename gets the claim of ADR-0052, which replaces nothing either. There is no overwrite/copy/delete fallback. Case aliases, existing destinations and unsupported publication refuse. The disk-commit latch and preallocated exported receipt are retained before fallible model loading/rebind. A late failure reports the actual exported-but-not-opened path and never deletes the committed result. Failed staging and host snapshots may remain as bounded recovery cache: cleanup never recursively deletes a mutable pathname that could have been substituted. Existing-target rollback, edited-result export, crash durability and actual macOS runtime/export qualification are not claimed.

The core-private `load_assistant_project` shares the actual loader/parser, requires embedded observations before `_data_range` axis generation, and refuses external scan/report declarations before outside materialization. The public `load_project` behavior is unchanged. Receipt admission reuses the existing assistant bounded UTF-8/depth/unique JSON wrapper; it does not assume the report JSON reader imposes assistant bounds.


### First-result loader and two-picker namespace checks

The copied result is a host-owned directory outside the runtime's writable root. All four loader entrances (capture, Session adoption, destination-local validation and postcommit reopen) use one checked real-loader door: hash closure and named-directory/retained-descriptor identity before/after loading. Linux reads through /proc/self/fd; macOS uses the actual physical immutable-copy pathname because /dev/fd does not support appended child lookup. This preserves the no-follow admission and real core grammar, not a second parser. It is not an absolute jail against an arbitrary same-user process changing host-private objects during a synchronous load; the runtime is never granted this path for writes, and namespace changes observed around the loader refuse.

Publication prepares syscall byte arguments, hashes and checks initiating currentness, then immediately reopens/rechecks both the actual selected parent and named stage before the common Linux/Mac non-overwrite rename branches. The pinned source alone cannot authorize a substituted name. The remaining instruction-level same-user namespace race is not claimed inode-conditionally atomic; no overwrite/delete/copy fallback or mutable-path cleanup is added. A selected-parent change observed before publication refuses instead of claiming the stale recovery pathname as successful.

The first native picker callback calls the Session's real saveAsCurrent(token) action before reading the initiating project's suggested name or opening the leaf dialog. That action and final completeSaveAs share the same SaveIntent owner/epoch/project/work-stamp/lease/readiness predicate. Repeated, Clear/account-retired, manually replaced or edited owners cannot open the stale second form. Cancellation and the final one-shot consumption remain intact.


### Disabled primary action and boundary-first reply wrapping

Disabled Send retains the existing themeBackgroundDisabled circular backing, with its actual disabled foreground/admission unchanged. Plus and user-message navigation remain transparent secondary actions; enabled Send/Stop keep the existing monochrome primary palette. Reply bodies use Qt TextEdit.Wrap (WrapAtWordBoundaryOrAnywhere), preserving word boundaries before falling back for unbroken paths/URLs/code. The passive document's nonbreakable-block correction remains; canonical/copied bytes, no-resource behavior and technical literal details are unchanged.


### Compact disclosure and recognized refusal details

Activity and technical disclosures use the same small centered chevron. Retained decision/item reference rows show one muted expandable outcome, with the existing app-authored explanation inside. Known decision fields receive ordinary labels; the unmodified JSON remains selectable behind Original payload. A decision/item pair never invents a user, Desktop destination or reason. Disabled-primary backing and boundary-first body wrapping remain as above.


File-removal controls use the existing transparent EA secondary-button treatment, a smaller glyph and the same compact action hit area. Only Flow's inter-file gap increases; each filename stays close to its own remove action. Original model IDs, disabled/accessibility behavior, responsive wrapping and literal elided names remain.


### Steady work text and one icon choice per appearance

The real work cue retains its existing execution/question/plan/visibility predicate and label accessibility. Working… stays at full text opacity. Its small fixed monochrome icon slot chooses once when the cue becomes visible between the simple ring and genuine EasyDiffraction BW mark, keeping that choice until hidden; hidden cues stop their animations. The BW source is unchanged easyscience/assets-branding easydiffraction/icons/bw.svg, git blob5813e570173676bc1ccb94868315b1ff880abff4. QtQuick.Controls.impl IconImage (already used by EA controls) supplies theme tint without a new effect/dependency.

Branded motion reuses the actual EA SplashScreen RotationAnimation and Edi WASM make_logo.py/splash.css curve:2160 degrees in2000ms, Easing.OutInElastic amplitude1/period0.3. It is not a linear approximation of the generated CSS keyframes. The simple ring uses the selected preview's1600ms linear loop. Existing zero translation-time behavior leaves a static icon. Neither icon represents elapsed progress, provider usage or a fabricated live operation; no status predicate, protocol, canonical message or auth state changes.


### Disclosure measurement uses the actual caption and fixed icon slot

Command/activity, technical and original-payload disclosure widths include the actual fixed glyph width, spacing and control padding, measuring the exact painted caption font and rounding its advance upward. Elision applies only when the available parent row is truly narrower. The original chevron is vertically centered without a height feedback loop. File removal keeps its existing compact hit area/transparent secondary treatment but aligns the glyph toward its own filename and reduces only their internal gap; the larger Flow gap between distinct files remains. Canonical text, selection, accessibility and disabled actions are unchanged. Actual geometry/render qualification remains required.

The small working icon uses the selected application themeAccent; the label remains steady themeForegroundMinor. Neither the selected once-per-appearance motion nor actual execution visibility changes.

Selected-file Flow uses the actual editor left/right padding for its inset and available width, aligning the first filename with message text without adding a second spacing constant or extending the scroll viewport.

The compact caption adds a short action/object excerpt from the pinned 0.162.1 structured CommandAction read name/path, list path, search query, file-change path, web query or tool name. It describes the supplied action, never an inferred scientific purpose or successful validation. Opaque shell commands use “Run shell command”; mixed structured actions use “Run combined actions”. No raw-shell heuristic or invented “Checked input data” claim is used. Literal targets/queries remain unchanged in retained payload/details; caption excerpts alone are bounded to three object words/40 characters and rendered as plain text. Existing actual public/original status accounting remains authoritative.

Caption excerpts cut only between Unicode scalar values. “Run combined actions” additionally requires every entry to be an actual known typed command-action declaration with the pinned required/optional field shapes; null, primitive, missing-type/required-field or malformed optional-field entries retain the opaque fallback. Canonical data is not changed.


### Stable sidebar sheet and return action

The app-bar opener is the robot whether the assistant is shown or not, blue while it is; it reads Open assistant or Close assistant. The sidebar has a button of its own beside it (ADR-0103 W7; the owner, 2026-12-30). Home/unavailable enablement, same toggle, preferences and focus semantics remain.

The existing fixed assistantFallbackHost is the popup's visual parent on every workflow page, not only Home. It already matches the window's app-bar-to-status-bar strip, current sidebar width/side and clipping. Previously rehostAssistant reparented Popup.Item into the target page's sideBar.parent; ContentArea is a real SwipeView, so the target page's moving transform also moved the popup during navigation. Keep activeAssistantHost and the initiating/current page/project references as logical focus/currentness identities, but use the existing stable window-content strip for rendering. Both main-page animations and the assistant's own enter/exit remain enabled. Actual reciprocal-transition geometry qualification is required; this source rationale is not a captured runtime claim.



### Bundled code metrics and report-style Markdown tables

The passive parser remains Qt MarkdownNoHTML with parsed images replaced and resource fallback blocked. Qt6.11's importer selects a system fixed font, although it copies the document's nominal size. Presentation overrides parsed inline/block code with the actual EA monoFontFamily (bundled PT Mono) and matches its x-height to the actual body font, scaling only code. Body uses the real QML font and scale. Font/colour changes reformat existing document ranges without changing source/history/copied text or reparsing HTML. Actual visual equality still needs font-metric/readback and light/dark qualification; nominal equality alone is not asserted.

Tables reuse report_html.cpp's thin outer/header rules, collapsed borders, zero vertical padding, horizontal spacing ratio6/20.4 and alternating/header shading; app theme border/content colours replace the report's paper palette. Parsed table/alignment/merged-cell and Markdown emphasis semantics remain intact. No external resource, new parser, arbitrary HTML or link action is introduced.

The parsed-table styling explicitly bridges Markdown's one-header-row semantics into QTextTableFormat before calculating its header rule/background and body stripe phase. Qt6.11.2 Markdown importer sets TH character boldness but leaves headerRowCount0; relying on that absent property was MD1. Every table in this passive document comes from setMarkdown with MarkdownNoHTML, so no heuristic over raw source, bold cells or arbitrary HTML is required. Parsed cells/alignment/spans and original content remain unchanged. Real document header/body/font/theme readback still qualifies the presentation; source metadata alone is not a visual-size claim.


The owner's larger working cue scales the actual decorative glyph by1.75 from its former0.75-font-pixel extent. Its allocated slot and label left padding use that same new extent, and the layout's minimum height contains it without overlap. Both genuine icon and steady Working text use themeAccent. Text, visibility/question suppression, per-appearance random choice, exact branded/simple motions, reduced-motion and hidden-stop behavior are unchanged. No new progress state or fake busy source is introduced.

### Purposeful titles and open table typography

Assistant tables use left-aligned header/value blocks, larger cell/frame spacing and no vertical borders. Only the restrained horizontal header rule and alternating row shade remain. Activity suffixes use an explicitly supplied purpose/description; missing metadata yields the truthful category/outcome alone, never a guessed goal from shell text or repeated file names. Retained source/copy text and passive Markdown resource handling are unchanged.



### Clear preserves a genuine managed connection

Clear discards the conversation and retires pending UI/result/file/context authority; it does not request logout. For an authenticated managed runtime it suppresses publication of the discarded conversation while retaining its bounded original protocol proof. It interrupts the known turn once (or waits for the actual admitted ID), then waits for the real terminal and correlated input/interrupt replies under the existing first revoke deadline. Only settled Clear uses the existing idle-only managed rebind, preserving actual account/catalog/process while retiring the old thread/workspace and requiring fresh context approval. Repeated Clear cannot refresh cancellation. Account changes, unknown refusals, transport failure and timeout remain authoritative failures, never forced ready/authentication. Sign-out/project replacement retires the pending Clear. No old rows or questions may reappear.


Clear cancellation settlement retires the completed revoke operation only after real terminal plus all correlated input/control acknowledgements, before managed idle reuse. Turn-bound interruption-issued evidence survives its RPC acknowledgement until that turn's terminal/owner teardown, so Stop→ack→Clear cannot issue another interrupt. The outstanding RPC ID independently retains acknowledgement ownership; repeated controls cannot refresh the first unsettled deadline. These correct CLR1/CLR2 from the complete private review; runtime proof remains owed.

CLR3 uses the existing single-control admission policy: while an interruption or its real input/control settlement remains pending, refuse new input before any row/wire/deadline change and retain its draft/account. An older pending interrupt ID cannot prove interruption of a different turn or be overwritten by Stop/Clear. Clear's issued evidence is strictly thread/turn-bound; a pending older control is separately awaited. A terminal no longer settles an unfinished revoke deadline: only terminal plus every owned input/control acknowledgement releases it. Both acknowledgement/terminal orderings use the same bounded settlement check; actual failures/timeouts remain authoritative. No new RPC map or public API is introduced.


CLR4 preserves only the established, exact pinned nonadmission recovery for an already-owned steer inside Stop settlement: genuine authenticated owner, matching thread/expected turn or its retained terminal proof, exact pending row and allowed reason remain mandatory. Its early return runs the same full revoke/clear settlement helpers; no unknown error, stale input or automatic replay becomes eligible. A pending start does not prematurely settle an active revoke scope.

CLR5 releases a discarded question's exact existing transport request through CodexAgent::reject after clearing its UI authority. The request table retires the ID/byte charge before the refusal write; answered/resolved/already-retired IDs are inert. No answer is fabricated, no old UI callback is revived, no new request map is introduced. An actual uncertain transport write retains the normal failure fence. Thus late old-thread resolution cannot orphan a charge across a preserved-process rebind.


CLR6 separates no-write question detachment/answer transfer from deliberate discard. A validated public answer takes the original RPC/key, clears UI authority without rejection, then calls the existing once-only CodexAgent::answer. Discard uses reject only; already resolved/answered IDs are inert. Failure/full workspace teardown detaches while its existing transport retirement clears records, and an actual resolved notification detaches only after releasing that known record. Every discard caller checks synchronous owner/auth/thread/generation retirement before proceeding or clearing diagnostics: Clear, Stop, sign-out, item completion, terminal handling and managed bind stop on failure. No fabricated answer, fake connected flag, private API or extra request map is introduced. Runtime answer/discard/reentrant-failure proof remains owed.

Initial assistant-result host preparation validates the existing canonical scientific definition plus exact parameter states/declarations and unchanged input/membership/edit evidence across ownership moves. ItemVec move generation renewal is not a user edit. The strictly captured WorkStamps belong to the FINAL ProjectViewModel owner and remain mandatory for every subsequent Save As/currentness check; unchanged_since is not weakened globally. No provider result or scientific value is synthesized.

### Context retirement is not account retirement

Successful selected-file add/remove and actual owner/disclosure changes invalidate their original native authority, not the genuine managed process/account/catalog. Host-owned selected snapshots and retained conversation remain. Existing file admission runs only when execution/retirement is settled; its own staging flag does not imply account logout. Ordinary project/manual-fit changes within the same approved scope invalidate scientific freshness only: they settle the original conflicting operation without interrupting the official turn or rewriting unrelated activity. A retained fresh inspection establishes authority for later operations; actual changed disclosure still requires real approval. Clear and scope retirement drain original correlated work naturally; only the AI Stop requests a turn interrupt. Explicit logout, unfinished/unadmitted connection preparation, unknown protocol/transport failures retain real process/account retirement. Retired workspace files remain available for explicit recovery; a new staged thread never relabels them as fresh. No authenticated assignment, manual approval bypass or new RPC ownership table is introduced.

FA1 preserves the matching old-turn interrupt-issued evidence through repeated binds, before and after its actual acknowledgement. FA2 propagates interruption-archive retention failure: keep the bounded original archive, retain the actual storage diagnostic and block new execution until explicit Clear, while real cancellation still settles and admitted file changes remain committed. No missing outcome is relabelled successful. FA3 contains the entire bool-returning context transition, including cancellation admission failure, at its ordinary Qt callback boundary; genuine authority failure uses the existing fail/retire fence without undoing or misreporting a published manual edit/fit. These are ownership/publication corrections, not a new request map or persistence framework.

FA2-R records the bounded cause of failed context-history retention separately from uncertain input delivery. Send refuses before encoding/consent/wire; sign-in and ordinary pending RPC/terminal/handshake notifications cannot acknowledge it. Explicit successful Clear owns releasing it. An unrelated preflight refusal cannot turn that retained-history block into account failure. FA3-R retires the chooser/result and notifies the committed project revision before the fallible context transition on both manual-edit/fit callbacks. Ordinary Session bind always completes consistent project/controller attachment even when context retention/cancellation fails; it does not throw a recoverable false return after Session's project commit. Existing actual fatal cancellation/account fences and pending control proof remain.

A user-click report link is resolved against its app-retained completed-message/workspace owner, never the newest workspace or an unvalidated URL. Report ownership survives context changes while its actual row/files remain; Clear removes it. The narrow desktop route accepts local relative/file HTML/PDF targets only, reads every path component no-follow with existing regular-file/identity/byte checks, and opens a host-owned immutable copy outside the runtime write root. It reuses existing per-file/aggregate selected-file bounds and UI-message count for retained views; unsupported/missing/stale provenance is visibly unavailable. Passive Markdown still fetches no resources or HTML, and only the explicit click invokes the platform viewer. No arbitrary external/script URL, shell invocation, provider lookup or project mutation is added.

HTML report viewing preserves a bounded no-follow snapshot of the actual report directory and local descendant assets with original filenames/relative layout, rather than renaming/copying its text alone; PDF remains single-file. Every entry/type/alias/count and each pre-read file/aggregate byte admission is checked before copying; original directory/file identities are rechecked after the complete copy. External/parent-directory assets are not acquired or promised by this first route. Actual self-contained/relative-asset report rendering remains a runtime witness, not an inference from an .html extension. Existing native-result verifier bounds remain unchanged.

Both successful explicit Clear paths release report row provenance, retained immutable views and their byte charge together through the same state helper. This includes Clear after genuine logout or transport failure. Failed archive discard preserves all three owners with the retained history; ordinary context retirement preserves historical read provenance.

Actual saved-result opening success/failure is retained as a chronological Edi-authored activity with a stable per-intent row ID, app-known human title and literal explanation. It does not impersonate a model response or treat writing a receipt as opening. Failure is emitted only while its exact original settled intent is still current; success requires the actual adoption return and the expected one managed bind, same final project and no later owner retirement. The existing bounded history/pending-row storage fallback remains authoritative; successful retention does not add the old duplicate floating opening-error banner. Technical payload remains secondary.

A validated terminal for an already retired Clear/context does not retry archive publication or turn a prior history-storage refusal into account loss. Pending steer proof records observed settlement separately from durable retention. Only that same owned retired-context/storage-blocked request may use its observed terminal for the existing exact known nonadmission recovery; ordinary requests still require genuine durable terminal proof. No unpersisted outcome is labelled retained and no result opening capability is minted from discarded output. The held storage diagnostic/block survives protocol cancellation settlement until successful explicit Clear.

The native Save As picker authorizes its selected parent root, including an alias to a writable physical directory. Export pins that resolved physical root and re-resolves/rebonds the same selected parent immediately before publication and reopening. The existing strict directory helper and every untrusted stage/final descendant no-follow check remain unchanged; a different alias target cannot redirect a pinned export. Child collisions/symlinks still refuse, no overwrite/fallback is added, and no directories are created through an unverified child path.

Review140: result notices are prepared before opening and published through an independent noexcept boundary with prepared-row/storage fallback. A post-adoption notice failure cannot become a failed-opening event. Runtime items cannot use the reserved ediOutcome type; only host-created rows select that title. Observed terminal proof covers both healthy Clear and context retirement as well as storage-blocked retirement, always with the original pending RPC/thread/expected-turn and exact known nonadmission reason. Discarded output is never labelled durable or used for report/result authority.


### Header focus-tooltip placement

The connection and Clear tooltips share keyboard-focus/hover availability and accessible names. The assistant header is immediately below the app bar, so these app-local custom tooltips open below their controls using the existing font-relative gap, instead of extending an above-control popup over the actual app-bar toggle. This preserves the stable global assistant parent, genuine account keyboard focus and ordinary single-click toggle; it changes neither the shared EA widget nor global animation/input policy. The original default tooltip outer padding, not just its text rectangle, is part of this placement boundary. Actual pointer/header-tab regression must be exercised with the real tooltip visible; no extra click or disabled-tooltip oracle substitutes for that check.


### Actual account allowance windows

The existing usage button reads account/rateLimits/read once after genuine managed account/catalog readiness (before any prompt) and when opened, coalescing sparse account/rateLimits/updated notifications into one optional full read. Only supplied bounded windows, bucket metadata and per-bucket credits are retained; no quota, currency, five-hour/week label, recovery permission or context-occupancy numerator is invented. Explicit empty bucket data is not replaced by older state. The ring clamps paint only and labels its most constrained actual window; details list all actual windows/credits/reset/duration and read time. Context occupancy remains independently unavailable.

Usage cache/request identity belongs to the genuine account/process epoch, not conversation generation. Normal Clear/context/project changes preserve it; actual logout/account/process retirement clears it. There is no imagined workspaceRouting identity from account/read. The exact optional read is handled before general RPC failures and cannot begin/settle/refresh inference activity. Optional timeout/capacity/unsupported/invalid metrics mark unavailable/stale without logout. CodexAgent retains bounded exact issued-ID late dispositions and may preempt an optional read before it crowds a required control slot/byte reservation. Genuine write uncertainty, malformed transport, unknown IDs and required request deadlines remain fatal fences. No polling, token/context percentage, credit/reset/email action, provider inference or new service is added. Runtime offline peer/UI and actual account availability remain to be qualified.


### Optional usage observation: required capacity and account visibility

Usage read remains optional at every shared required admission door: client requests, incoming original reverse RPCs, answers/rejections and the physical outgoing queue. Exact issued optional identities retain their bounded late-response disposition when logically preempted. Optional writes start only with an empty physical queue and required pending-byte/slot headroom. QProcess cannot retract already-buffered optional bytes: one bounded existing-limit required-byte holding slot preserves the exact complete original record until the physical queue drains. The existing physical write cap is unchanged. Required logical queue ownership is admitted independently of the optional FIFO head; the holding slot is bounded by retained_record_bytes and retains its first control deadline across appends. Full records transfer once; partial write/EOF/error/required timeout retires delivery without replay, rebuilding from changed state or activity/deadline refresh. Process retirement discards the old exact ownership.

Sparse notifications advance a nonallocating update serial. A read started before a newer observation may supply only stale data; it cannot erase the notification and declare freshness. Refresh remains coalesced and bounded, with no polling or response-triggered retry loop. Account/process epoch and a separate nonallocating snapshot visibility latch govern cached values, including immediate sign-out initiation and allocation failure in best-effort JSON clearing. Conversation/context retirement preserves a genuine account snapshot; a later account cannot expose its predecessor's cache merely by becoming ready.

Canvas invalidation distinguishes supplied zero usage from no supplied window, including availability/visibility recreation. The Usage dialog shares AssistantSkillsDialog's actual viewport, chrome/body accounting, available scroll width and EA AsNeeded/noninteractive scrollbar. All actual windows/credits stay bucket-bound; stale/unavailable and context-unavailable remain honest. Static source-path review is not compiler, peer, rendered or live allowance qualification.


The initial optional account usage observation is issued only after the genuine required skills/thread bootstrap reaches its ready callback. Final model-catalog readiness records the account epoch but does not start an observation that the immediately following required skills request would preempt. Popup-open/sparse-update refresh and exact optional priority/disposition remain unchanged; no polling or response-completion retry loop is added.


### Usage fills the compact circle, not an outer button ring (2026-10-16)

The user explicitly wants the small account-usage circle itself filled proportionally, with no outside button ring. Its existing hit area/navigation/dialog and real-window accessibility stay unchanged; the secondary ToolButton background is transparent. The actual most-constrained returned usedPercent fills that fraction of the inner circle using themeAccent. No allowance is invented: unavailable has no numeric fill, known zero has zero fill, and the genuine remaining/reset/bucket/credit text retains its original meaning. Availability, actual percentage, theme and size changes repaint. This does not add polling/context-percent estimates or alter waiting animation.


The usage ToolButton's assigned contentItem is a framework-sized host, not a glyph-size promise: hiding the backing does not remove its implicit size. The child Canvas is explicitly centered and bounded to the intended compact EA unit size, clamped to the host's available dimensions. The normal hit area, keyboard/dialog behavior and every data/theme/availability repaint remain. It no longer relies on implicit dimensions of a Control-managed contentItem to constrain drawing.


### Clear and reentrant row projection (2026-10-16)

The assistant's app-local Rows adapter owns model keys while message values borrow the retained canonical JSON history. A successful archive Clear could leave old model keys until the queued render; those keys then read null roles from the empty canonical array. Ordinary assign publication could also be reentered from Qt data/insert/remove/move/count notifications: a nested latest assignment changed the source, but the outer key target could continue and reinstall stale keys.

The existing adapter now serializes its assign transactions. Nested requests only mark a newer projection; the current Qt begin/end transaction finishes before the adapter drains the newest canonical array and announces it. This applies to the same adapter's message, model, skill and selected-file rows, without changing the shared RowTableModel protocol, adding a second payload snapshot, or invoking Controller code from a retention/event hook.

The existing clearHistoryNow API boundary reconciles model keys against current canonical history after an actual committed discard, on all authenticated/disconnected/deferred attachment return paths. Failed discard does not reconcile/erase retained data. A nested newer owner is presented from its current history; a stale Clear cannot manufacture an empty replacement history. A presentation allocation failure keeps the actual discard latch, records the existing warning and queues a normal render rather than claiming archive rollback, authentication loss, or successful durable output. This closes model projection; account, cancellation, attachment and retained artifact authority remain their existing separate contracts.


### Assistant report link reuses the main Report page (2026-10-16)

Owner013474622 supersedes the unapplied separate report-generation design. The
exact user-click URI `edi:report` navigates to the CURRENT project's existing
Report page via `AppState.open(AppState.Page.Report)`, only when the current
Session project exists and the same `reportPageEnabled` guard used by the normal
Report tab is true. The existing page owns its normal ReportViewModel, preview,
plots, Contents and export controls; no report model, native tool, Worker, HTML
artifact or new filesystem authority is created. A navigation link is not a
saved/historical report, convergence statement or successful export receipt.

The existing AssistantMessage anchor signal and pointing-hand cursor are
unchanged. AssistantPanel intercepts only the exact internal URI before its
existing row-bound protected file-report router. Every other link still uses
that router and its retained provenance, no-follow/path/byte/view checks. A
missing or disabled current Report page opens the ordinary app dialog with a
plain-language explanation. No arbitrary URL opener or project replacement is
introduced. The versioned project-assistance skill names the exact current-page
link; its catalog digest changes without claiming a new native capability.


### Native working-folder scope

Choose working folder uses the existing native FolderDialog pattern with one host-created VM intent capturing the actual Session/project/controller revision, selected-file/connection generations and accepted-input/account epochs. Only its current one-shot picker callback can replace the host's pinned physical folder; chat/provider paths are not setters. Cancel or stale/unavailable selection preserves the earlier scope. The visible folder is Session-owned, separate from account/conversation/report read leases. Normal contextual retirement preserves genuine account/catalog/history and admitted selected snapshots, prepares a fresh execution thread and revokes old write authority. A picker-authorized folder change does not ask the same scope permission twice; complete first outgoing-data disclosure and any changed scientific data remain separately guarded. No native save/report operation is registered by this increment.

The existing app-private descriptor boundary pins the physically selected directory, refuses protected host-storage overlap and checks its identity/access again before new request/native admission. Pinned official runtime0.162.1 thread/start config replaces the workspace-write table with exact app-owned staging plus the chosen folder, network false and both temporary-directory exclusions true. Thread readback must return that exact root set and unchanged cwd/provider/reviewer/approval policy; every turn/start sends the same explicit sandboxPolicy. No named broad profile, external grant, inherited extra root, filesystem read jail, continuous same-user rename guarantee or global profile mutation is promised. Without a folder choice, the existing app-owned temporary workspace remains the complete writable scope. Removed/unavailable roots refuse fresh requests honestly; local pre-RPC staging refusal preserves the actual account.


The working-folder extension owns the earlier selected-snapshot cache: it now lives under protected AppLocalDataLocation/assistant/input-cache, alongside the already protected creation/result/report leases, rather than a default temporary-directory sibling that the user could accidentally grant. Picker retirement consumes its one-shot ID before native dialog closure across context/bind/Clear/Stop/sign-out; a retirement interval refuses new folder intents and mutual picker starts. Clear does not silently reset the chosen folder or release historical report provenance on ordinary context changes. Returning to temporary mode uses the same actual intent/currentness/consent door as choosing a folder. Both preserve genuine account/catalog/history while replacing obsolete execution context; actual protocol/auth failure remains authoritative. Complete created-project context is augmented through the same private grant/action envelope before the original creation commit, preserving its native receipt and selected-byte ownership.

A locally unavailable root before thread submission or Send is a definite refusal with no input admission; a vanished root during a genuine thread reply does not turn valid policy/account evidence into logout. Exact policy comparison still uses the declared root set, and all subsequent Send/native admission requires the pinned physical root to remain current. Scope transfer only preserves already approved data for the exact unchanged owner/stamps/selected-file/account/input generations. A first or changed outgoing data disclosure is not fabricated. No continuous filesystem lock, read isolation, supported edited Save As, newly registered save/report tool, or live platform witness is claimed. The grant is ordinary folder read/write scope; prompt/objective rules preserve originals and native model adoption/Save As retains its own strict currentness and external-disk guards.


The new folder actions extend the existing explicit header/composer keyboard cycle rather than relying on default focusability. Forward order is Usage -> Choose working folder -> Use temporary folder when visible/enabled -> composer; reverse follows the same actual controls. Missing/disabled folder actions are skipped in both directions, preserving the existing app-bar/popup focus boundary and active-operation behavior. This owns the preceding Usage-to-composer route; no new focus framework or shortcut is introduced.


### Retire the staged Python launch prerequisite (2026-10-16)

ADR0009/0015 require a self-contained C++/QML production app. The historical staged-scripting bootstrap recorded above is superseded for normal app launch: actual app native DynamicToolSpec dispatch uses the existing C++ Session/ProjectVM/FitVM/core doors, and the current production launcher/runtime/skill guidance has no consumer of EDI_AGENT_PYTHON, EDI_EXTENSION_DIR or PYTHONPATH. The developer app-with-crysta launcher therefore no longer installs the default binding environment, builds/imports the edi extension, or injects those Python paths before launching. It retains the genuine local crysta native build, pinned/local SDK distinction, app bindings-OFF graph, CI refusal and forwarded app arguments. Explicit Python binding development/tests remain separate declared commands; build metadata tools may still use development Python. This is source dependency closure, not a claim of tested packaging/platform sign-in or complete assistant capability.


### Native positioner intrinsic sizing at startup (2026-10-16)

The working-folder controls use QtQuick Flow within the existing ColumnLayout. Flow inherits the native implicit-size positioner; its implicitHeight is read-only in the pinned Qt6.11.2 import and already follows its laid-out children. The invalid childrenRect-height assignment is removed. The existing Layout.fillWidth and spacing determine wrapping, and the native intrinsic height supplies the layout's preferred height; no extra height binding, feedback loop, component or sizing framework is introduced.

The finite application-QML positioner audit covers direct Flow/Row/Column/Grid and locally derived root types, including nested objects: no other implicitWidth/implicitHeight property assignment on a positioner was found. Ordinary controls' writable implicit-size assignments remain. Actual Main instantiation, wrapping and affected controls still require the original runtime consumer; C++ compilation and syntax parsing alone do not prove QML startup.


### Optional genuine visible native actions (2026-10-16)

The owner requested both fast native execution and optional human-like controls. Show actions is off at each new app Session; toggling it never creates an extra scientific approval or a different provider loop. Normal native capabilities remain unchanged. The mode exposes only an actual singleton value/free input and the existing available single/joint fit. Creation, relation editing, multi-input batches and unavailable/filtered widget paths refuse before writing; no pointer animation decorates a hidden direct scientific mutation. Native inspection reports the actual mode. Full create/import, selection/scrolling, save and accepted-best visual workflows are not supplied by this slice.

This owns the compiled EaElements.RemotePointer prior art and app demo_driver real QMouseEvent/QKeyEvent/QTimer principles. The old RemoteController imports QtTest/QtMultimedia and is excluded; neither dependency nor blocking wait is added. The helper reuses the matched pointer's move500ms, press100ms and click-relaxation500ms, plus RemoteController's character100ms as asynchronous timers. Controls are host-selected by exact actual ParameterItem identity/path and genuine named tab/value/free/fit widgets, never provider QObject selectors or a command language. Hidden, clipped, disabled or missing controls refuse; actual event delivery and model readback determine the result.

The sidebar's preference is retained while the manual controls are temporarily revealed. Finish, question and programmatic retirement restore ordinary sidebar visibility, respecting the user's current preference. Genuine manual input instead marks a takeover scoped to the actual current project before cancellation, leaving the manual sidebar exposed until the user explicitly opens the assistant. This avoids changing geometry/focus over the original press/release, key, wheel or touch event. It never replays an event or overwrites the preference; a replacement project does not inherit that takeover. The Stop slot remains present during takeover so cancellation cannot shift app-bar targets before the same event is delivered. The new mode checkbox extends the actual Usage/folder/composer Tab/Backtab chain and skips disabled controls. Only an explicit AI Stop interrupts the official turn. Genuine conflicting project input supersedes the original visible operation with factual partial results before the same event continues; harmless input and application switching do not interrupt the turn. Old timer/completion callbacks can neither hide a replacement pointer nor settle a later RPC.

ParameterField and ParameterCell now own an app-private view-only draft guard: paced text is not accepted by ordinary focus-loss/editingFinished. Only the prepared final Return releases that guard. Cancel resets the current model binding rather than replaying an old number or leaving a valid partial number to commit after focus loss. The real setter enters an exact prepared editor receipt, so the existing recorded Undo/validation/publication path remains authoritative. Fit completion is prearmed before the real Start fitting release and remains owned by the actual FitReport, independent of fallible running/presentation notifications. No scientific rollback of later user edits or fabricated worker completion is used.


### Visible input discovery, draft preflight and contained cleanup (2026-10-16)

Both the named-tab/fit and exact-parameter lookup doors own DemoDriver::find's two-tree convention: search window QObject descendants and recursively include actual visual childItems, deduplicating them. Select an actual current-window visible/enabled on-screen unclipped center; no hidden/offscreen match is a substitute. Actual event/readback still decides whether the supported control committed.

Before hiding the assistant or changing focus/navigation, value/free/fit all inspect the current focused ParameterField/ParameterCell ancestor for a manual draft. Any text different from both current displayed and full committed value refuses before input. The helper repeats that guard before actual navigation/press and excludes only its exact owned paced draft. It does not commit, overwrite or focus away from a pre-existing manual draft. Its cancel guard is released only after the current committed binding has been restored, never before a fallible view cleanup.

Balancing release, timer stop, editor finish, pointer-hide/active notifications and original completion each have their own containment and original-request checks. Failure of one does not terminate a noexcept path or skip the other prepared cleanup. A failed refusal diagnostic uses the already owned native uncertainty/response roles and fences further work; it never invents a durable outcome. Public Start fitting separately contains real Worker cancellation and observer diagnostics; a submitted worker keeps its real FitReport callback. A cancellation trace failure after the actual flag is set keeps the original worker/RPC and refuses new work rather than logging out merely because that new cleanup notification failed. No permanent-allocation guarantee or fabricated completion is implied.


### Explicit managed sign-in and bounded bootstrap diagnostics (2026-10-16)

The genuine Sign in with ChatGPT choice starts the official interactive managed flow for a missing account or known API-key/Bedrock account. Those other credentials never authorize model/inference/API billing, forced login success or an implicit logout/copy. Each genuine Sign in attempt admits at most one interactive login request; a subsequent read that still reports a non-managed account refuses honestly instead of reopening browser login. Unknown/malformed account variants still refuse, and the official runtime remains authoritative for configured login restrictions and actual account completion.

Skill discovery returns global/plugin errors alongside the requested workspace. Well-formed errors outside Edi's staged workspace do not invalidate complete required Edi registrations. Relevant or malformed errors still refuse. Required paths must remain exactly registered, enabled, unique and named by the actual bundled index; staged bytes must match its existing SHA256. Missing/changed/disabled content, aggregate bounds, thread policy and exact writable-root/currentness checks remain fail-closed. No global profile or skill is altered.

Bootstrap failure reports only a fixed app-owned stage/method/reason through existing lastError and the existing connectionFailure dialog, for example checking bundled skills [skills/list: SKILL_DISCOVERY]. No raw exception/server text, account/email/login IDs, auth URL/query, paths, contents, response payload or stderr is exposed. Fixed reasons distinguish reply shape, request admission, account kind, login/browser, catalogs/required skills, thread/root policy and publication; unknown failure stays fixed. This addresses concrete response classes and makes the still-unobserved Mac failure attributable; it is not a claim of qualified live sign-in. Owner authorizes draft push before verification, with checks to continue afterward.


### Implicit workspace in official root readback (2026-10-16)

The pinned official WorkspaceWrite compatibility projection represents the exact current working directory implicitly and may omit it from additional writableRoots. After the existing exact cwd/policy check, Edi therefore includes that workspace once in its effective returned set. A separate explicit-entry set still rejects duplicates, including repeated explicit cwd. Every explicit root must be an admitted root and the complete effective set must exactly equal the requested workspace plus genuine chosen folder. A missing chosen folder, extra root, changed cwd, malformed root or changed network/tmp/provider/reviewer policy still refuses. Requests and permissions are unchanged; no canonicalization, alias acceptance or extra filesystem grant is introduced. This corrects the owner-reached thread/start THREAD_ROOTS representation failure, without claiming live Mac sign-in qualification.


### Prepared native document export foundation (2026-10-16)

The native save implementation reuses AssistantResultExport, not a second directory publisher. Its new app-private input captures an ALREADY bounded real-writer document set into the same protected immutable result snapshot/receipt/no-follow/real-loader boundary. It admits all path aliases, complete fixed native closure, byte/count/directory roles and SHA-256 metadata before any destination file/copy; it does not make an unbounded upstream scratch save safe. Existing selected-result capture now shares the protected snapshot constructor.

Native automated export accepts the genuine shared pinned AssistantWorkingFolder capability, not a provider parent string. Writes duplicate its actual directory descriptor, retain that grant and recheck current physical identity after original host currentness and immediately before the existing no-overwrite rename. The ordinary picker Save As constructor remains. Both routes independently load protected source bytes and verify the destination-local stage against that exact closure, then keep the existing immediate committed latch. There is no overwrite/copy/remove fallback or unsafe mutable-path cleanup.

A chosen runtime root is writable by the official agent. The actual parser therefore never reads its mutable children directly: before commit the exporter preowns one bounded protected validation slot; after commit it verifies/copies actual published bytes by retained descriptors into that slot and uses the same real loader there. Repeated reopen validates/reuses the same slot. The final published namespace/closure is checked again, and a postcommit failure remains committed rather than claimed rolled back. The displayed model/path/modified/Undo are untouched by this foundation.

This private foundation is not registered as a save tool. The actual native writer still requires pre-growth bounded preparation before conversion/currentness/derived work/serialization; the pinned SDK save_project alone provides no such admission. Original request/account/current project/stamps/Stop ownership, complete outcome and artifact budget reservation and worker settlement must be wired before any native save registration. No app-owned scratch output, posthoc byte check, copied model losing computed provenance, Python fallback, arbitrary root or accepted-best/trial claim closes that dependency. No runtime/platform/packaging or genuine save success is claimed by source inspection.


### Complete current native saving integration

The prepared-document exporter foundation above is now consumed by the actual
normal-mode `save_project` original-RPC operation. The native picker pins the
physical parent; the model supplies only a fresh basename. Before real work the
host jointly admits original record/row/response, immutable source/container and
prepared factual-outcome roles. Actual worker completion remains owned through
Stop/Clear/sign-out/context retirement; the shared worker hold includes saves.
Successful explicit Clear still immediately removes UI authority and does not
repopulate discarded rows when the real worker later settles. Failed Clear keeps
its retained archive, actual warning and existing execution fence.

Real no-overwrite commit, actual-byte reopen verification and active same-PVM
saved-state landing are distinct facts. Their exact original record receives
preowned truthful state at each latch before fallible presentation. The final
conversation outcome reports these facts chronologically through the existing
native row, without a new report/artifact UI or floating success banner. Ordinary
working-folder/file actions do not log out or destroy selected snapshots/history.
The saved root remains user-owned; protected captured inputs/reopen leases stay
within existing bounded file/collection/count and lifetime checks.


### Occupied export destinations refuse before staging

The shared AssistantResultExport state checks the fresh leaf through its pinned
parent descriptor with fstatat/AT_SYMLINK_NOFOLLOW before mkdirat. An existing
directory, regular file, symlink (including dangling) or other occupied object,
and lookup errors other than absence, refuse without creating an export staging
directory. Both ordinary fresh-result Save As and native current-project saving
use this same admission. User destination bytes and link targets are untouched.

This is an early side-effect admission, not a replacement for Linux/Mac atomic
no-overwrite publication. A destination introduced after preparation still
refuses at the final no-replace rename. Existing bounded unpublished recovery
retention remains for such later failures; no mutable-path recursive deletion
or false inode-conditional cleanup guarantee is introduced.


### Visible presentation belongs to the running request

The first genuine visible action exposes manual controls through the existing
showingActions property. Finishing its widget input releases only that tool's
parameter/edit/fit-preparation state; the still-running authenticated request
keeps the sidebar exposed across subsequent actions and read-only gaps. Actual
terminal/retirement, failure, question or Stop releases presentation through the
existing notification/retirement seams, independently of genuine Worker/report
settlement. No widget, scientific edit lock or original RPC is retained merely
to keep the sidebar closed.

Real manual input between tools is owned by that same current native receipt.
It marks the existing manual-takeover presentation policy before settling the
original operation, then preserves the genuine event/target. The marker prevents
reopening over that event. Window/toggle changes can retire an unavailable
original tool without requesting whole-turn interruption.
A fit shown step by step is not settled by a press or by typing: only an edit the
project takes, or its Undo and Redo keys, end it (ADR-0149, point 9).
While any dialog of the window, modal or not, or a file chooser is open, whoever
opened it, such a fit waits: no step starts, nothing is adopted and no time limit counts. A
press beside most dialogs would close them unanswered. The chat says once for each
dialog that the fit goes on when it is closed.
One gate (`shown_fit_gate`) is asked directly before each act that changes something or ends a
step by time: a press and its release, a chosen row, a stage's result, the final result, an
ordinary fallback, a refusal by time. It looks first whether the fit was stopped or its
project closed, then whether a dialog is open, then whether the project is in the middle of a
change. A result that is ready while a dialog is open is kept and taken once after it closed,
never after Stop or with the project closed. A press that meets a dialog before its release is
taken back without its action and made again after the dialog closed.
Stop, closing the project and closing the window work as before.
The pointer shows a click only for a press its target received. A folded group is
opened by a real click on its title; an action done without a press shows the
movement alone.
Old cleanup checks the captured receipt and replacement widget before changing
presentation. This does not implement missing widget navigation or background
insertion, and does not treat animated pointer movement as user input.


### Deferred covered-focus enforcement and explicit report-message sizing

The existing covered-input focus guard schedules coverage-change enforcement
through the same Qt.callLater function used for focus changes. It rereads the
current coverage and respects genuine manual takeover, instead of synchronously
changing a dependency while its coverage binding is notifying. The guard remains
active for current covered controls; no old-page focus is captured.

The current-project Report-unavailable message uses the same explicit
contentWidth/contentHeight convention as the existing assistant connection
dialog: fixed available width constrains its plain wrapping text, whose
implicitHeight determines content height independently of popup availableHeight.
No report generator, URI permission or historical artifact authority changes.


### Common editor drafts block assistant navigation before blur

The existing AssistantWidgetInput manualDraftPresent preflight covers the common
ValueField and TextCell editors as well as ParameterField/ParameterCell. The
common editors expose a readonly dirty predicate using their OWN commit rule:
ValueField compares text with its inherited displayed value while editable;
TextCell compares text with shown, including the numeric display formatting.
Comparing against raw full precision would mark an unedited numeric cell dirty.
The same text/id/integer/numeric and clearable/invalid/partial editor variants
are covered; validation success is not a condition for protecting a draft.

Quick operation-page/Main/Extra following and every existing real visible
Navigation/Value/Free/Fit click consult that same helper BEFORE a focus change.
An unrelated manual draft refuses the assistant action without changing focus,
text, editor/core state or Undo. The helper does not commit, clear, discard,
validate or restore a manual draft. Existing parameter assistant-owned draft
exclusion and cancellation/commit rules remain unchanged. Read-only tools and
non-navigating saving acquire no new restriction or permission. This closes a
prior-art common-editor gap, not a general property/navigation executor.


### Compact genuine working-folder caption

The existing native working-folder selection and temporary-workspace actions
retain their actual intent/grant/currentness boundary and keyboard chain. Their
caption now shares the Show actions row: the actual chosen path's basename is a
single plain-text, middle-elided label, with the full actual path in its tooltip
and accessible name. An empty path explicitly names the app-owned temporary
workspace; a filesystem root retains its nonempty root spelling. A long basename
has no minimum/preferred layout width and gives way to the existing checkbox.
This is presentation only: it does not turn text into a grant, alter selected
files or conversation authority, toggle action mode, add a path editor, or open
a file. Sent-attachment acknowledgement and hidden-chat Working remain separate
UX changes, rather than being claimed by this compact caption.


### Acknowledged input presentation retains file authority

The original void send entrance is preserved. The composer uses a narrow
submitDraft entrance returning the actual admitted public user-row UUID; that
return is not acknowledgement. It consumes text only when that exact row has
reached durable completed status through its original successful input response,
and only if the actual editor revision/text and presentation owner still match.
Refusal, uncertain write, failed archive retention, rebind and a newer identical
draft do not erase unsent text. Real IME preedit/composition changes also advance
the editor revision, and acknowledgement never clears an active composition.
Independent steering acknowledgements keep their
own original row IDs rather than matching an arbitrary new equal-text row.

After a lost connection the message box still belongs to its conversation: any
text in it is saved to that conversation's existing record when edi closes or the
box has gone to another conversation, account or project, after a draft another
edi saved there meanwhile. After a crash the draft is the one last saved, so a
sent message can be offered again and text typed since is lost.

A user row owns bounded plain descriptor snapshots in its ordinary history
payload: actual selected ID, filename, byte length, readability and format. It
contains no copied file bytes, source path, credentials or provider reasoning.
Existing complete row/history admission and durable publication apply to this
payload. Pending/refused rows do not display it as sent. Only the exact durable
completed row makes those descriptors sent presentation. Old history without
descriptors remains valid. Fresh selected-file UUIDs distinguish later additions.

The selected-file model gains a presentation-only pending role derived from
actual completed history; its canonical Controller collection, immutable bytes,
hashes, native receipts and scope consent are unchanged. Sent chips move to the
user bubble rather than calling removeSelectedFile to hide them. An explicit
idle Remove remains available on each still-selected sent snapshot and uses that
same ordinary removal/currentness door; historical descriptors remain after
revocation and claim no current read lease. New files and refused-send chips stay
in the composer. Presentation is bounded by existing selection/history limits,
with no unbounded sent-ID store or duplicate archive.

### Shared genuine Working cue outside the hidden conversation

AssistantWorking extracts the existing panel cue, assets, accent, per-appearance
choice, exact rotations and reduced-motion/hidden-stop rules. Both panel and
statusbar use its actual agent_active/no-question/no-plan predicate. The hidden
chat instance reserves its measured width beside the independent fit area in
keysFit and roomFor; it neither replaces fit results nor infers activity from fit
progress or canCancel. Home may show this genuine active status too. The actual
Main panel visibility remains request-wide through showingActions, original
workflow host and user preference/manual-takeover precedence: final request
settlement returns the temporarily hidden panel once, while a later explicit hide
or genuine manual takeover is not overridden. No idle transition from sign-in,
picker, Stop or stale callbacks is treated as a successful completion trigger.


### Selected-file projection retains its original continuation

The ordinary picker, explicit removal and acknowledged-input presentation share
one selected-row publisher. Before model notification it owns a bounded serial
and the original receiver, State, project, Controller, generation, file epoch,
connection epoch and desktop account/input identity. Every post-notification dirty
flag, error and caller continuation checks that original proof, including catches.
A nested projection in the same project supersedes the old continuation even if
it later fails to prepare its rows. A deleted or rebound receiver is never used
for old presentation cleanup. Serial exhaustion refuses further projection.

Picker creation expects only its own prepared retirement epoch and cannot install
a chooser for a reentrant replacement. Selected-file admission finishes staging
and transfers the admitted descriptor before any context/model/retirement signal.
Later presentation failure or receiver replacement does not turn an already
admitted selection/removal into a false result, and old cleanup cannot release a
new chooser's staging. The real core selection policy, immutable source ownership,
file limits and explicit removal semantics remain authoritative. Send likewise
returns its actual admitted row independently of a later presentation failure;
only the original successful response and durable completion acknowledge it.


### Own retirement and original pre-write admission

Ordinary selected-file admission and offline import use the existing context and
workspace cleanup. Their original local continuation is advanced only where
usage_retire actually commits its own account epoch, before usageChanged is
emitted. Every subsequent helper/caller checks that same proof. No epoch delta is
inferred and no post-callback owner is recaptured. Genuine account/input/project,
selection or projection replacement still retires A; offline use needs no login.
The existing sign-in, account-update, sign-out and failure cleanup callers share
this exact transition boundary rather than guessing an increment in a caller.

The first managed transport in this ADR already prepares each input before its
physical write. That prepare callback now checks the original receiver/scope,
input receipt, thread/turn, disclosure and folder before inserting any pending
owner. Each inserted RPC/result/native entry is associated with its actual
original value. Retention, pending-row publication and catch cleanup recheck the
original proof and those entries; cleanup never removes B's ownership or fences
B after an old retention failure. Optional usage may become unavailable without
retiring a healthy request, but a real observer's scope replacement prevents A's
encoded request from being admitted or written. Successful durable response ACK
remains distinct from original row admission and transport uncertainty.

CodexAgent keeps local QObject/process-generation lifetime checks across its
existing optional-usage preemption, deadline, before-write prepare, deferred
flush and request/discard boundaries. Receiver destruction, synchronous failure
or replacement stops the original continuation before another member access.
This does not add a hook or provider method, alter framing, limits, optional-ID
late ownership, physical holding slots or first deadlines, replay a request, or
replace the existing process/account policy. These changes extend the original
ordinary selection and managed transport implementations together.


### Required retirement and original process callbacks

Required account revocation has a different owner from a selected-row
projection. A fatal transport failure, explicit sign-out or required workspace
retirement first records its existing retiring/disconnected admission state,
then carries the original receiver, State, controller, project, generation and
account identity through notifications. A refused Send, picker or same-owner
presentation update cannot cancel that retirement. Real account or project
replacement still ends the old continuation. The ordinary selected-file/import
and before-write paths retain their stricter file, connection, input and
projection identities. Actual admitted selections, message acknowledgements and
Worker final settlement remain factual; retirement does not manufacture an ACK,
erase canonical selected bytes or undo scientific work. The existing retiring
state remains set through the last retirement callback; a nested admitted file
change keeps its factual source update but cannot restart cancellation or create
a second account epoch for that same retiring transport. Once cleanup has ended,
ordinary offline selection remains available. The original fatal explanation is
retained independently of later presentation changes.

The first managed official-agent transport owns the same boundary in both its
helpers and their callers. Read/deadline and receive/preemption loops retain the
original QObject, QProcess and generation through synchronous callbacks before
another map, record or channel access. Started, stderr and finished callbacks,
including catches, cannot fail or detach a replacement transport. Failure
revokes its original maps before notification and publishes its original cause
before process termination can synchronously report exit; after that notification
only the captured process may be stopped. Explicit retirement detaches its old
process first and thereafter cleans up only that guarded process, including its
existing bounded shutdown timer. No new provider operation, public API, capacity,
ID class, deadline, replay, holding slot or scientific mutation is introduced.


### Common publication and factual refusal diagnostics

The common state publisher evaluates each property lazily: its original weak
receiver/State, controller/project, generation, account and admitted-input owner
must still match before a getter, after it and after its signal. A destroyed or
replaced receiver stops the old loop and its catch before any later member read.
Synchronization, model/catalog assignment and their actual continuation/catch
callers use the same rule. Catalog scalar selection commits before model signals,
so a nested explicit selection is not overwritten by the old post-signal path.
A sync already publishes its final state; an old caller does not enter a second
redundant notify after that common publisher returns from a replacement.

A refused input has no new factual-error ownership. For an already disconnected,
blocked official account, ordinary not-admitted Send and known picker/removal
policy refusals preserve the current nonempty factual error rather than replacing
it with a context-consent/busy message during that error's own notification.
This reuses the existing error value, not a new fatal cache or a changed native
error slot. Real new transport/native/calculation/storage/IO failures retain their
existing factual setters and may supersede it. An actually admitted input/source,
explicit Clear and genuine recovery retain their existing clears and owner fences;
no old diagnostic is rebound to another account or Session. Newer factual errors
are not suppressed, and refusal neither acknowledges input nor grants recovery.
The public lastError getter and ordinary signal set are unchanged.

Common history/model publication retains actual committed facts after observer
failure. Lifetime catches suppress only the already-retired original continuation;
an exception in the surviving original scope follows its existing handling. The
existing working-folder commit remains factual while its weak original cleanup
cannot clear a newer owner's transition. No callback ban, extra public hook,
capacity, scientific mutation, provider protocol or error-history store is added.


### Ownership after synchronous publication returns

The common lazy notification and row-model publishers can safely stop after an
observer retires their original receiver. Their normal return does not prove
that a calling bootstrap, control, provider or Worker stack still owns that
receiver. Each actual continuation carries the original weak receiver, State,
binding, account and admitted input proof and checks it before its next member
read, predicate, cleanup, outgoing request or catch. A replacement cannot become
current merely because an inner publisher returned without throwing.

The existing file proof separates admitted input identity from presentation
supersession. `input_current` retains the original receiver/State/controller/
project/generation/account/native-input/file/connection checks; `current` also
requires the original projection serial. Notification keeps its original broader
publication predicate. Strict selection/admission operations retain `current`;
normal protocol/control caller continuations use input identity, so a refused UI
attempt cannot acquire authority or unnecessarily retire a factual result.
Own file retirement updates the same carried proof at the actual epoch increment
before any chooser callback. Own sign-in/logout and offline scientific-context
retirement carry their existing exact account transition through the helper;
there is no guessed delta or recapture of a newer owner. Scientific project/fit
connectors keep their previous required offline cleanup behavior; ordinary
selection context operations retain their stricter presentation predicate.

Bootstrap model and skills settlement, question rejection/answers, cancellation,
turn/item/terminal handling, usage request/update/catches, queued core delivery,
project/fit connectors and their actual failure tails check the caller's original
proof. Queued core work captures that proof at the original event/request boundary,
not after it reaches a later owner. Immediate transport results remain local until
the caller proves scope; a request/answer that already transferred its original
ID is not repeated, relabelled as unwritten or assigned into a replacement.

Native terminal and creation predicates themselves check the weak receiver and
original State before reading ledger/current-call members. Exact original edit-id
and attachment cleanup remains identity-based even when presentation retires;
no later helper/call is cancelled. Permanent native teardown still works when
publication is disabled. Actual completed Worker reports, committed creation/save
and discarded archive facts remain owned by their original local records/latches.
An old continuation cannot invent failure, roll back science, release a newer
owner or abandon the real final-delivery/once boundary to improve presentation.

Session attachment returns also check their original weak State before any
post-bind/post-drain member read or catch. The existing attachment-depth and
explicit deferred-Clear boundary intentionally belongs to the actual Session:
it may reconcile the current canonical history after a real discard, while
independent Session replacement tokens and exact target checks still decide
whether the originating candidate attached. No stale stack force-clears a newer
history or turns a committed discard into failure. A redundant second sync after
successful bind is removed because bind already synchronizes its owned result.

This extends the prior common publication, prepared save/manual-completion and
transport ownership patterns. There is no new observer ban, signal suppression,
callback executor, model API, protocol/deadline/capacity change or error cache.
The factual error/refusal lifetime policy above is unchanged: original causes
survive known refused attempts; genuine new failures, admitted inputs, explicit
Clear and real recovery retain their existing ownership and reset rules.


### Guarded preparation and deadline returns

A successful inner publication return does not grant its caller a new owner.
Send honors the existing thread-preparation result and rechecks its original
strict draft proof before publishing a preparing message. Definite preparation
refusal preserves its actual diagnostic and the unsent draft; it does not claim
that a new conversation is being prepared. Working-folder adoption likewise
stops optional readiness publication after failed preparation while returning
the factual already-committed folder choice.

Clear retains its real archive-discard latch before cancellation or readiness
work. Starting a cancellation deadline can synchronously publish expiration,
so Clear checks the same original input proof before entering its next
settlement helper. An expired, deleted or replaced caller cannot read or update
another owner. Terminal preparation attempts after a committed Clear retain
that committed fact without interpreting preparation refusal as success.

These are the existing guarded-helper and transport-deadline caller rules.
No callback is suppressed, proof recaptured, deadline changed or request
replayed. Original admitted replies, consumed identifiers, native Worker
completion and required offline/destructor retirement remain unchanged.

## Account identity and outgoing-context entry

The original connected account label opens the existing account/usage dialog,
which shows the current connected identity as literal wrapping text and retains
its existing read-only usage refresh. It does not invoke sign-in, approve
outgoing context, capture a draft or alter file/context permissions. The
disconnected Sign in control retains its original connection-dialog entrance;
Send retains the existing required-context approval flow. Sign-out and actual
account changes update the same identity binding, without a stored email copy.


## Account controls, allowance presentation and signed-out sidebar

The original account/usage entrance and Clear action remain the authority for
account operations and conversation retirement. The header now places Clear,
the remaining allowance and the account initial in that order. Account and
Usage use separate compact ordinary dialogs. Only real account email/plan and
actual supplied usage windows are projected; missing identity uses a neutral
icon and missing usage an en dash. The most constrained supplied window sets
the remaining percentage. Its normal foreground changes to the theme warning
color below 25 percent remaining and error color below 5; bar fill still shows
the actual used fraction. Stale observations are explicitly labeled. Opening
Usage invokes the existing read-only refresh; opening Account grants no project
or context authority. The eye control in the original composer toolbar toggles
the existing Show actions setting, with an accessible state. While it is on, it is filled with the accent colour,
as the listening microphone is, here and in the status bar.

Until actual sign-in readiness, the original chat/composer and ordinary
sidebar controls are hidden, while their draft/history models remain intact.
The empty area uses the existing scientific empty-state typography and exact
text “Sign in to use the assistant”. The single header Sign in entrance remains;
authentication Cancel, required retiring-work Stop and sidebar Close remain
usable. Signed-out drop input and stale authenticated file-choice completion
are refused at the original file-intent boundary. Ordinary offline scientific
file selection keeps its existing separate manual entrance. Global Preferences
remains available. Real account/project/input retirement, matching ACK/history
retention, Clear, native validation, Undo and Worker semantics are unchanged.

These controls use actual object identity and current geometry. No coordinates
or layout instructions belong in skill guidance. Existing working-folder and
context-consent behavior remains separate; these presentation changes do not
implement a new folder grant or conversation-continuity policy.


### One composer model and effort chooser

The original separate model/effort combos used the provider model Rows, current
selection and existing guarded setters. A single light rounded pill now shows
the same actual model and a visually muted effort label. Its ordinary bounded
popup contains two single-selection DataTables with shared radio/label widths.
Model selection refreshes the original dependent effort choices and keeps the
popup open; effort selection returns to the same pill. Default is still the
original empty provider-default token, never an invented model or quota.
Actual unavailable models remain disabled. Keyboard and pointer activation use
the same original setters; busy/auth/current assistant and popup-intent checks
prevent an old control from affecting a replacement. Popup retirement and queued
focus retain the same captured intent; Escape/outside close returns focus only
to the original eligible control. No hidden compatibility combos remain.

Footer Add, eye and history arrows use consistent circular light theme fills;
Send and Stop retain their stronger original styling and behavior. Eye checked
state retains the accent. No catalog/backend/session/scientific policy changes.


Each chooser table uses its own exclusive ButtonGroup, so genuine mouse/Space
activation cannot clear the current radio. After an original setter returns,
the same popup intent reconciles its instantiated group's checked button to
the actual selected model/effort; refused and same-value setters cannot leave
a false selection. Delegate creation retains its authoritative value binding.
Rows.text is explicitly interpreted as the string “true” for availability in
both focus traversal and choice admission; disabled middle rows are skipped.
The pill's real Return/Enter press calls the same guarded opener once, consumes
auto-repeat and release, and leaves native Space/pointer activation unchanged.


### Sign-in entry preserves the original control and divider

The disconnected header entry retires only the pending context-send intent and
opens the existing AssistantConnectionDialog through its declared API. It writes
no undeclared dialog property. Account access remains the separate authenticated
branch, and genuine dialog accept/reject and context-approved send handling stay
unchanged. Its custom label delegates foreground color to the original Button
contract, including hover, pressed and disabled states. The passive sidebar edge
paints above both signed-out and authenticated backgrounds on either sidebar
side; it adds no input surface or changed button geometry.


### Robot head shares the existing work presentation

The shared sidebar/status work cue chooses once per visible appearance among the
existing ring, branded mark and the same icon-font robot head used by the app
bar. Its text and accessible name are "AI working...". The robot and branded mark
use the existing elastic logo rotation; the ring retains its linear rotation.
Actual agent activity with no pending question or plan remains authoritative.
Hidden cues and reduced motion stop and reset the glyph rotation.

The app-bar assistant button animates only its displayed robot content under the
same work predicate, while visible and enabled. Its selected columns glyph stays
still. The original ToolButton content, hover/theme state, hit target, focus,
accessible purpose and sidebar action remain intact; the button itself never
rotates. Ending work, input-required state, hidden/disabled control, selected
columns or reduced motion stops and resets the content rotation. No additional
backend activity state or filesystem authority is introduced.


The signed-out assistant prompt uses the original shared EmptyStateLabel, as the
existing chart empty states do, instead of copying its font/disabled/wrapping
properties. Its exact sign-in text, centered placement, bounded width and
signed-out ownership remain. The shared component supplies the original WordWrap
and visual style; no separate empty-state implementation or new registration is
introduced. The existing sign-in entry, native foreground and passive divider
correction remain intact.


### Brief sign-in and context disclosure

The existing connection/context dialog presents a few short human-readable items
first. Its existing Details toggle reveals the complete current capability and
sharing explanation plus the unchanged selectable, read-only exact context.
Current runtime access can expose measurements and permit workspace writes; that
limitation is stated upfront, with no promise that measurements stay local or
that model tools are Edi-only. This presentation change does not enforce a new
privacy or filesystem policy. Stale claims that native Save is unavailable are
removed; actual operation outcomes remain authoritative.

The separate Inspect outgoing context link is removed. Original Send still opens
the same dialog when context approval is needed, and only its original accepted
context signal can resume the exact captured draft once. Authentication,
connectionAttempt, current-owner/account/conversation checks, refusal, Cancel,
IME, ACK and native save/science behavior are unchanged. No second approval
window or scientific form is added.


### Account, allowance and model chooser use the ordinary dialog layout

The connected header initial is inside a fixed square native button with a
contrasting circular background, native foreground hover/pressed/disabled state
and focus ring. The account card uses the actual email and supplied plan (initial
capitalization, muted), tight identity spacing and a separate, more distant
icon-font Sign out action. The supported account response supplies email/planType
only: no full personal name is invented or derived from an address.

Model/effort uses the original app-centered AppDialog, standard margins/colors
and two side-by-side original DataTables. Shared measured radio/label columns
show full labels and all rows at natural size; only actual viewport overflow
scrolls. Keyboard focus reveals its real selector in that viewport. Existing
selection, unavailable-row skip, genuine inputs, owner/retirement and Escape
semantics remain. The composer pill has one measured text-space between model
and muted effort. Fixed circular action rectangles and the same layout spacing
keep previous/next/visible Stop/Send edge gaps equal; the width budget counts
whichever Stop/Send controls are actually visible.

Usage has only Session limit and Weekly allowance rows, actual percent used,
rounded accent bars and relative reset. The supported five-hour and seven-day
windows map by reported duration, never primary/secondary position. The most
constrained matching actual window is selected across buckets. Missing windows
show Unavailable, stale snapshots Last known. Other durations remain actual
constraints in the header's all-window minimum and its accessible tooltip,
without inventing a Session row. Bars turn orange below25 percent remaining and
red below5; otherwise use the accent. Reset labels derive only from supplied
reset time, updated once per minute only while the authenticated dialog is
visible. No context-occupancy, credits, balance, raw timestamp or duplicated
technical summary is presented. Account epochs, refresh-on-open and quota
observations remain original backend facts.

### Used allowance and native header presentation

The header and allowance details consistently display the actual supplied percent used, including values above 100; threshold colors still use the remaining allowance. Missing and stale observations remain explicit, and the most constraining supplied window governs the header. The clear glyph matches the composer action glyph size while retaining its full button target. Assistant action backgrounds use neutral keyboard-focus cues rather than blue outlines; the Show actions eye retains its checked glyph accent without a checked outline. The Assistant title strip uses the original Main/Extra TabButton resting `contentBackground` semantic color, separately from the body and passive divider.

### Human details and exact technical context

The outgoing-context dialog's Show details/Hide details link uses the native accent color in both states. Human-readable disclosure appears first. The exact current context remains unmodified, read-only and selectable, initially collapsed behind a separate Show technical data/Hide technical data link within Details. Closing Details closes that technical presentation too. These controls only change disclosure presentation; authentication, approval, cancellation and the current data-exposure warning retain their original behavior.

### Avatar, allowance tracks and native table extents

The avatar circle is smaller than its unchanged native button target, with a contrasting resting fill and a permanent border slightly darker than that fill. Allowance rows exist only for supplied Session/Weekly windows; when neither is supplied a single compact message explains their absence. The rounded track is always outlined, with its colored fraction inset inside the border. Relative minutes include a separating space. Sign out follows the first native SideBarButton row's vertical-center icon/text convention and keeps the same left edge as account identity.

The chooser accounts for the original table border using actual native top/bottom margins and positions the original attached scrollbars using the standard native ScrollView geometry and reserves their measured implicit width/height only when the application viewport requires them. Its natural dialog extent includes those real dimensions, bounded only by the application viewport; scrollbars do not overlay the last row or the right edge. Column widths, row heights and fonts remain the original native values.

Composer actions and the model pill have no border in any state; keyboard focus uses the existing neutral hover fill, and Show actions, while on, is filled with the accent. The avatar and allowance track retain their separately requested faint outlines.

### Native border and chooser margin balance

The Usage track uses the existing application `appBorder` token in both palettes, retaining its thin rounded outline and inset actual fill. The chooser's natural width includes only content and its original side padding, without an invisible scrollbar gutter. Bottom padding matches the original native side-padding dimension. The same native scrollbars occupy those outer padding areas only for actual overflow; the table viewport remains clipped, so neither bar covers a row or steals the right edge. This removes the earlier cross-axis extent calculation while preserving native fonts, border-safe table rows, controls and currentness.

### Continuous reply-table paint and contained status activity

The original report table uses restrained horizontal rules, left-aligned cells and header/even-row shading. Replies keep that convention with additional space around and inside cells. Qt Quick's TextEdit does not paint complete QTextTable cell backgrounds: its native text nodes can shade only individual text runs. The existing AssistantMarkdown helper therefore also supplies passive scene-graph rectangles behind the same editor, using its single MarkdownNoHTML QTextDocument and native layout coordinates. It does not parse another representation, insert source characters, accept HTML or fetch resources. Full rows are shaded continuously, with a thin header rule and no vertical separators. Native cell padding remains visible at the outside edges, and decoration is contained within the editor viewport. Selection, link positions and copied semantic text remain the original editor's.

Table decorations admit their old/new retained rectangle buffers and maximum live scene-graph rectangle geometry against the existing UI-history capacity before allocation. Presentation overflow/failure preserves the complete original as literal text. Layout/content, width, font, palette and document changes refresh only the original document's presentation; weak receiver/document and presentation-revision checks abandon superseded callbacks. No full-message raster image or additional resource loader is retained.

The inline robot uses the bundled icon font's actual tight ink rectangle, including its bearings. Its centered ink diagonal fits the original icon slot at every rotation; the existing other two symbols, animation, reduced-motion reset and steady activity label remain. The original visible-action Stop moves to the status activity's right side, using the fit-status glyph size and native cancel handler. Its original widget identity and manual-takeover/press-release slot persist. The whole activity plus Stop participates in status width accounting and keeps the bar reachable on Home when needed; chat Stop and independent fit controls retain their original behavior.

### Ready consent submission and bounded status presentation

A Send-triggered approval retains one original composer receipt through asynchronous thread preparation. The receipt includes the actual text and IME revision, conversation owner, selected-file revision, current project, account and model/effort. Approval marks that receipt eligible; submission waits for the authenticated backend to become idle with the same context. A transient Connecting label is presentation, not account replacement. Cancel, conversation/account/project/input/model changes, newer text including identical retyping, or an actual manual submission retire the original pending send. The receipt is consumed before the automatic submission, and only the original admitted row's actual acknowledgment clears text/chips. No failed or admitted send is replayed by readiness notifications.

The status bar reserves the assistant activity and Stop target against its own viewport before allocating fit space. Complete original fit values, result control and progress remain in a native horizontally scrollable viewport when they exceed the remaining width. The original Stop receiver stays at the bar's right edge during chat presentation changes, manual takeover and its native press/release. Existing fit controls and actual value text are retained.

Table row decoration follows the native cell content origins and cell padding once; table blocks have zero additional vertical margins. Each next native row origin supplies the preceding row's shared boundary, including native border rounding. Wrapped lines expand their own row; shaded and unshaded single-line rows have the same ordinary cell padding. The same editor, semantic source/copy, resource restrictions and selection/link coordinates remain authoritative. GUI preparation failure still attempts complete literal text. Failure of owned scene-graph allocations instead deletes the complete partial owned decoration tree and returns no decoration, leaving the original editor intact; the rendering callback never accesses its GUI-thread document. The header keeps the last known actual used percentage during refresh without a stale suffix; internal freshness and missing/error handling remain.

## One project folder and application-owned IO

The separate assistant folder links/caption are removed with their backend grant,
writable-root, raw-staging and provider-result-writer dependencies. The existing
Project Create/Save destination controls are the only destination UI. Account
entry remains the account/usage dialog; it does not grant a folder. Current saved
project IO is Edi's owned native Save operation, not a reusable model write grant.
The required short Send disclosure continues to preserve the original draft,
revision/IME and attachment receipt through backend readiness and one actual ACK.
It accurately says that stock read-only execution can still expose general reads,
tools and measurement data; optional exact technical context remains available.

The original statusBar.project item now opens a standard application dialog with
the full selectable current project folder and native Copy/Open actions. Unsaved
projects have no path action. Original owner/path replacement retires this
presentation; a matching pathname alone never grants access. No separate AI path
or new destination wizard is introduced. Existing working/Stop placement,
viewport reservation, native table geometry and stable used-usage text remain
unchanged by this folder flow.

### Status folder presentation ownership

The original project-folder dialog installs one complete owner/path presentation
record. Its derived public owner/path bindings can notify ordinary observers;
no old opener writes another field after those callbacks. Opening, Copy and Open
folder each retain that exact record and check receiver lifetime, Session owner,
path and presentation identity before continuing. A reentrant new owner, a new
opening for the same owner/path or destruction supersedes the old opener. The
same standard dialog and unsaved behavior remain; no callbacks are suppressed and
no old opener restores or reopens a newer presentation.

### Application Preferences skill sources

The first manual door is the existing application Preferences dialog (ADR-0017 §12), with the original LinkedStructureGroup/DataTable add, enable and remove conventions. AI assistance contains that same table pattern and a genuine FolderDialog. EasyDiffraction is the built-in source's user-facing name; its repository/resource path is not presented. It can be disabled but not deleted. A local row represents the exact selected package/collection and physical directory identity. Its opaque ID is independent of row position. There is no new chat skill browser, science form, project folder grant or provider capability.

Preferences remains available without assistant sign-in. Its controls refuse changes while the assistant owns active work. A native row captures its original owner, opaque ID and configuration revision on press; an intervening replacement/configuration update cannot transfer that click to another row or owner. Folder completion consumes an original one-shot owner/account/project/input/configuration receipt before callbacks. Cancel, project/account/input retirement and dialog destruction retire only that chooser. Closing Preferences also retires its original outstanding chooser. The ordinary global settings store persists enabled source rows; opening Preferences explicitly reloads them. Reading an unchanged configuration does not change approval. Missing settings explicitly default to the built-in source, whereas unreadable, malformed, oversized or failed-write settings are assistant-invalid and never fall back to built-in instructions. That error cannot unwind ordinary Session construction or project replacement. Explicit reload/source correction can recover. All-disabled is a valid empty instruction catalog.

The current chat/header/composer, account/usage, palette, original scientific controls, Save, input and folder-free read-only lifecycle remain the existing implementation. This feature adds instruction-source preferences, not filesystem write authority or a privacy boundary against the runtime's other existing tools. Local capture uses the existing Unix native filesystem boundary; unsupported local platforms refuse. Injected restricted compatibility controllers retain their separate existing behavior. Native UI, persistence faults, provider discovery, race/fault injection and C++/Qt qualification require the actual consumer; source/grammar checks do not certify those intervals.

### Source-dependent consent publication

The original Send wrapper treats the consent getter as callback-capable. Each
branch checks its captured weak receiver, State, project/controller, account,
input and presentation proof before any refusal, member access or notification
after that getter. A changed source can retire the original offer; it cannot
transfer the original draft's Send authority to its replacement.

A factual source reload, invalid configuration or committed edit updates the
existing context-preview notifier synchronously through the original guarded
context lifecycle. Its continuation carries only that helper's own account
transition. The same good configuration keeps its approval; actual replacement
abandons old publication. Neither a timer nor a later archive render supplies
the disclosure bond. A first source load with no prior execution context
publishes the initial offer without retiring an unrelated account.

The existing composer and pending-send receipt functions also recheck their
original assistant/project, draft revision (including newer identical input),
file revision, model/effort and account after source-dependent getters. Offer
creation reuses that captured context rather than obtaining replacement values
mid-construction. The original dialog's accepted continuation retains its
existing disclosed-context object identity across sign-in, failure presentation
and the consent getter before emitting approval. Cancel, the real ACK and
consume-before-submit ordering remain unchanged; no new visual control or
public receipt API is introduced.

Receipt predicates can synchronously publish source changes and return failure
because their original component was retired. Every outer caller saves that
result and checks its captured component and assistant before any subsequent
property access, signal, cleanup or dialog opener, including false/null returns.
A failed draft capture emits no submission signal. A live old pending intent
may be retired only while it is still the same intent; it cannot clear its
replacement. The original consume-before-submit order also checks its receiver
and empty slot after the notifying property change. These checks extend the
existing consent receipt, with no new signal, control or callback suppression.


### Vertical-only assistant scrolling

The connection disclosure, its failure and wrapped technical-data views, and
the equivalent wrapped account, usage, skills, plan, attachment and composer
views explicitly disable horizontal scrollbars. Their content follows the
available width and retains native vertical scrolling; an unused horizontal
track must not intercept the final row's controls. This follows the existing
assistant message views. The model/effort chooser and fit-status viewport keep
their intentional horizontal scrolling. Original activation, focus, selection,
authentication and pending-send receipt behavior remain unchanged.


### Dedicated runtime ceiling and closed outgoing scientific roles

The first runtime integration used the complete official app-server package and its general tool/instruction discovery. The Edi-only flavour extends that same pinned app-server target and acquisition; it does not add an executor, protocol wrapper or second serializer. A narrow product source patch supplies immutable ToolPolicy and isolated-session attachments at the common thread constructor, forces Direct exposure and compares the final parsed nonempty advertised catalogue to both the captured request and actual dispatch definitions. The original dispatch guard precedes hooks/handlers. Startup/turn/config/parent/history entrances cannot relax this ceiling; the original final sampling boundary rechecks actual schemas/settings and refuses implicit tool declarations or media. The dedicated initial/refreshed context route omits inherited repository/global/plugin/environment/permission-root fragments while retaining explicit app-captured enabled task guidance. Model/effort choices keep their existing meaning; a changed choice establishes a fresh verified thread.

The explicit edi.runtime-policy/1 proof bonds the pinned source-patch identity, package flavour, actual thread/admitted turn, exact original settings and parsed catalogue. The product CMake-generated expected patch digest is independent of server-supplied proof. Real target archive/executable hashes remain separate build/qualification facts; an unbuilt archive cannot be enabled. Official account/authentication and app-owned local cache/session/input/Save IO remain distinct from model authority. Packaged unused executables do not become advertised or reachable tools.

Earlier raw read_selected_file and complete unprojected context descriptions are superseded for the dedicated runtime. The original outgoing context/native-response entrances use one closed typed role projector before Qt JSON encoding; top-level wire objects identify edi.assistant.outgoing/1. Native parameter values/SUs/units, current calculation/fit state, finite objectives and reader counts, opaque input IDs and factual applied/partial/committed/reopened/active/once outcomes survive. Raw measurement arrays/images/snippets/filenames/filesystem paths/content hashes/arbitrary native error text do not. Fixed error codes replace errors; native originals and local recovery receipts remain exact. Genuine user text and deliberately enabled captured SKILL instructions remain intentional outgoing roles, never new file/write/network grants. UTF8, measured UTF16 and construction owners use the existing joint VM/transport reservation policy before growth; no capacity increase, fixed headroom or truncation is introduced.

Enabling a dedicated package requires separate genuine package/app positive and forbidden-negative/sentinel qualification, including real native scientific and Save outcomes. The stock build retains its candid general-tools/raw-exposure warning until that proof exists; source authoring, a requested read-only setting or a model's text cannot establish enforcement. The existing GUI, nine vertical-only ScrollView policies, consent/draft/ACK lifecycle, Preferences sources and original scientific controls are preserved.


### Dedicated runtime: final wire and bounded ownership

The dedicated flavour validates the original final HTTP and WebSocket request after conversion, not merely a typed prompt. Regular Responses carries the exact admitted nonempty function catalogue in tools; Responses-Lite carries precisely one original developer AdditionalTools item whose parsed function catalogue is identical. Other namespaces, duplicates, extras, deferred/hidden callables, unknown/media/agent/compaction history and foreign settings refuse before inference. The same captured ceiling already binds the reachable original router and pre-effect dispatch. No model or effort is substituted to make an unsupported request pass. Dedicated WebSocket requests carry the full current admitted history and catalogue rather than an implicit previous-response history delta. Original authenticated account routing/residency and protocol headers remain separate from scientific context; arbitrary configured headers, project/workspace metadata and request contributors are not forwarded to inference.

The app verifies proof requestedTools against the digest of the actual original thread/start catalogue, avoiding a new schema-tree construction during incoming proof handling. Its 32-byte retained identity, actual proof replacement, compact encoding and temporary digest use the existing joint owner budget. Fixed proof-field/name views use bounded stack storage. Original before-write and projection receipts still guard settings and owner transitions. Serialized wire, LF-appended line, old/new deferred buffers and the actual QProcess queue are admitted together with current app/parsed/unread roles before growth and transferred only on the original process/generation. No capacity, fixed headroom, live-outcome eviction or retry is introduced.

Dedicated model compaction, memory summarization and realtime are not supported: their original common entrances refuse before hooks, history replacement or a separate model request. A long dedicated conversation may therefore reach a factual capacity refusal; the user can explicitly Clear or begin a new conversation. It is never silently compacted/truncated, restarted or replayed. This is a scoped runtime limitation, not an alternate compaction engine. Existing stock mode and the candid current exposure warning remain until a real dedicated package and app pass independent enforcement checks.


### Declared instructions and transport ownership through retirement

The dedicated instruction exception selects only each immutable declaration's exact id/SKILL.md entry with the captured SHA-256 identity. Both instruction sizing and construction use that selection, as does the original captured-skill catalogue. The wider local package inventory, resources and fingerprint remain useful for local currentness/staging; resource text or measurement files do not become instructions merely by residing beside SKILL.md. Disabled/all-disabled sources still contribute no configured instruction body. Declared text/digest/UTF-16 and encoding owners are admitted through the existing joint budget.

The original transport applies the same joint remaining-output view before stdout/stderr chunk reads, replacement assembly, delimiter splitting and parsed-record construction. Local chunks, old/new assembly, raw record and parsed representation keep their separate encoded-byte roles through callbacks and exceptions. Ordinary wire/event/depth/record caps and exact original record bytes remain; no raw diagnostic text becomes an outgoing error. One active stdout delivery drains subsequent available bytes after callbacks instead of recursively replacing its current record charge.

Authority retirement does not erase factual stack ownership. Original read/write/request/deferred and diagnostic frame counters settle only when their actual scopes return, even after a generation changes. A replacement start refuses while those frames or any retained role remain, and while the original detached QProcess has not actually been destroyed. No timeout, supervisor, automatic retry or weaker owner fence substitutes for that lifetime fact. Old queues/frames can therefore temporarily make reconnect or new growth unavailable; they cannot donate room to a replacement before destruction. Once the old owners are gone, the existing explicit connection flow can start normally. Original uncertainty, admitted-input/ACK/once and scientific/Save facts are unchanged.


### Instruction decoding and terminal transport delivery

Captured declared instruction construction admits the decoded UTF-16 body beside the already reserved final instruction buffer and its encoded role. The decode reservation is acquired before conversion and outlives the decoded QString, including allocation failure. Exact declaration identity, text, Unicode validation and all existing limits remain unchanged.

The same original stdout reader owns delivery through nested process completion. A finished notification records EOF only for its captured process and generation; if delivery is active, it leaves that reader to drain complete assembled records and final buffered bytes. Only after those local owners settle does the original reader apply the existing unfinished-work interruption and detach that process. Earlier genuine failure, cancellation, retirement or destruction wins; no request is replayed, no final reply is invented and process death is not success. There is no added timer or grace period.


### Pinned archive license alias

The existing offline runtime builder preserves the pinned upstream source's single bubblewrap LICENSE alias as a regular copied file. It resolves only that exact archive entry to the pinned same-directory COPYING regular member, verifies its declared size, content identity and mode, and copies the target bytes and mode at the alias path. No filesystem symlink is created or followed. Duplicate normalized member identities and unknown, absolute, escaping, special, unresolved or chained/cyclic links are refused. Both original source and platform-package entrances use the same extractor; the exception is source-only and a new owned extraction root prevents existing filesystem nodes from redirecting writes. This compatibility correction does not establish compiler, package or enforcement qualification.


### Pinned release workspace lock versions

The pinned upstream release workflow documents that a release tag updates the workspace manifest version without rewriting local package versions in Cargo.lock. The offline builder reconciles only that exact release mismatch before applying its source patch and running the original frozen build. It requires the pinned original lock identity, derives all local package names and inherited versions from the original workspace members and path dependencies, and changes only their version fields from 0.0.0 to 0.162.1. A complete parsed comparison preserves every external dependency version, source, revision, checksum, edge and other metadata; unexpected input or any wider delta refuses without dependency resolution or fallback.

The original lock bytes are retained beside the normalized lock as Cargo.lock.original. The separate generated build-facts document records both hashes and byte counts, the actual workspace version and affected local package names. Archive pins remain original archive identities; normalized lock bytes are never described as unchanged upstream input. No Cargo update/fetch or dependency selection is performed by this normalization helper, and compilation remains cargo build --frozen. This source/preparation correction does not establish a compiled package or runtime enforcement.


### Visible parameter arrays retain one original call

Parameter/free arrays extend the original NativeWidget scalar adapter and the relation/background factual-sequence pattern. The existing whole-array native preparation is validated and released before visible input; the prepared atomic edit is never executed in Show actions. One original call owns the typed bounded cursor, per-entry weak parameter/native identity and current editor. An initially unavailable original route refuses before any scientific input. Each entry rechecks the original owner, account, request, revision and fresh control membership; no-op entries settle before navigation/filtering/input. Existing final-event native validation and per-change Undo remain the only scientific effect path.

The cursor's settled prefix is separate from its cumulative factual-applied and current uncertain latches. A current applied receipt survives Stop/publication callbacks even before the helper completion arrives. Confirmed entries advance only after actual consumed/applied/published readback and original refresh; uncertain entries are never replayed. The original RPC/record/ACK and objective presentation settle once for the whole request. Visible complete/partial facts never imply GUI atomicity or rollback, and settled no-ops do not imply a scientific write.

The existing joint VM/transport budget admits the typed container and decoded path roles before growth, one current editor/filter/numeric conversion and original helper restoration, and the original maximum result/row/response variants before input. A weak frame registry continues to count actual retired callback-owned cursors, call records, receipts and outcomes until their last owner returns; resetting the active widget is not release. The registry owns no callback or project. Old/new results and helper delivery remain inclusive under the existing caps; there is no donated budget, added headroom, whole-project copy per entry or new resource framework. Original source-policy, approved skills, native scientific data and Save semantics are unchanged.


### Current original parameter binding before visible admission

A selected block name and a cached QObject path are not a live control binding. The original ProjectViewModel's sole ParameterRegistry current maps/items and original model parameter roles are authoritative; deferred-deletion children are never lookup candidates. Instrument additionally requires its original selected native experiment/model and usedByProfile visibility role, including the retained-free-but-inert case. Cell requires the actual selected native structure and exact six Cell model/member pairs. Analysis requires the actual current table parameter role, preserving its scan scope. No fallback, profile/selection change or extra input is inferred.

The same pinned registry/model/ParameterItem/native member/path is checked before scalar/array no-op, each currentness continuation and the genuine final event/readback. The original creation child's scalar parameter path uses this same entrance. An initially unavailable later array entry refuses the whole request before earlier inputs; a later retired binding stops with the original factual partial/uncertain result. Original scalar result shape, atomic normal mode, per-change visible Undo, old-owner once/ACK and retained callback budgets are preserved. Added weak identities are part of the existing typed frame size, and scalar path/callback backing uses the same prospective and retired-frame accounting as arrays.


### Catalogue selection before thread creation

The original catalogue selector also serves the official runtime's initial and replacement-thread bootstrap. After the complete validated model catalogue and current account are available, the common stock/dedicated thread-start entrance resolves the existing saved, explicit or offered fallback choice before requesting its effective default effort. This internal bootstrap does not publish ready or enable busy user setters. It requires the original account/owner projection, exact current catalogue, connecting state and no live thread or other active-operation cause; these are rechecked after preference loading before selection can mutate or thread creation can continue.

The original hidden/unavailable filtering and model/effort compatibility rules remain shared with ready-state selection. A valid saved choice restores as before; an unsupported or unavailable saved choice retains its saved value and warning while the ordinary offered fallback is used. Only a genuine explicit ready-state choice persists a preference. No model/effort literal, permission, catalogue validation or skill/consent/policy check is bypassed.


### Inline working ink and transient control presentation

The shared working cue extends the original IconLine/DigitText baseline and
native tight-ink convention. Its text-ink centre aligns all three symbols;
asymmetric label padding contains the original rotating slot above and below
that centre. The bundled robot ink is scaled by its diagonal to the circular
logo's maximum paint width, including during rotation. The existing symbols,
font, animation, clipping, visibility and reduced-motion reset remain shared.

Usage keeps the last valid same-account indicators while refreshing without a
transient cached-status label. Freshness/account retirement and missing values
still belong to the existing usage state. Composer action backgrounds use the
original hover, pressed and keyboard visual-focus states; restoring ordinary
pointer focus after closing the model chooser does not keep it highlighted.
Keyboard navigation and the existing chooser ownership are unchanged.


### Activity purposes and local technical copy

The original activity disclosure uses its full bounded retained purpose on one
elided line across the sidebar. Existing operation and recorded-status icons
replace the caption's category/status words and leading chevron; the whole
native checkable button still expands the original details with keyboard and
accessible checked state. A command's structured action metadata can supply an
actual purpose, never guessed shell semantics. Its recorded command/public
status agreement still controls whether completion is known. Native uncertain
outcomes are not presented as confirmed success.

The internal dynamicToolCall type is not an ordinary explanation. Its unchanged
canonical payload stays in the indented Technical details. A standard adjacent
Copy action uses the existing local ApplicationInfo clipboard door to copy that
whole current payload even with technical text collapsed, then briefly shows
the native check glyph/Copied label. Original row/payload identity is checked
around clipboard callbacks; retirement or replacement cannot retain feedback
for another row. No automatic copy, provider send, parser or retained science
change is introduced. Original literal command/output and selection stay exact.

The common activity explanation distinguishes public activity status from a
native unconfirmed or applied-unconfirmed scientific outcome. Both tooltip and
accessible name explicitly retain that uncertainty; an unknown activity status
is not promoted to success. Command retained/public disagreement continues to
use its original truthful explanation. The native activity Button owns the same
styled hover tooltip as the original ToolButton, honoring the application-wide
show-tooltips preference; attaching explanation text alone is not hover delivery.


### Approval recovery keeps its original offer

The original connection dialog compares exact captured outgoing-context text,
with its original component/account/project/model/effort and opening/retirement
owner, before and after callback-capable getters and approval. Parsed JSON is a
presentation object, not the offer identity: the shared context notification also
announces consent-required changes, so successful approval may rebuild that
object without changing the offered bytes. Only the still-owned original offer
can emit approval; the existing composer receipt consumes the original draft
before its single submission when backend readiness arrives. Clear, replacement,
changed draft/files/model/account, IME and Cancel retain their original fences.

A retained native/history outcome remains consent-required and separately blocks
approval. The original composer keeps its draft and existing inspection/Clear
diagnostic instead of reopening an approval which cannot settle that outcome.
An already-open original approval becomes unavailable while that fence holds;
the public send entrance preserves the same retention cause. Explicit Clear is
still the only discard door; this does not retry native work or claim that an
uncertain import was rolled back or completed.

The original Panel binds every offer to the dialog generation before its first
callback-capable draft capture, including a same-visible presentation and an
entering/reopened popup. The explicit presentation entrance owns that token;
the later opened transition does not mint a replacement. Acceptance publishes
its captured token, and Panel checks that exact original intent/token before
marking it approved. A current newer identical draft can never inherit an old
acceptance. The genuine accepted close does not retire its pending once receipt.


### Native recipe refusals stay typed and actionable

The existing explicit creation recipe and native reader remain authoritative in
both modes. In particular its line-segment background requires at least two
actual supplied anchors; no background or scientific default is invented.
Structural/text/number/array/profile recipe validation before native admission
uses a small app-owned typed refusal. The original reply carries closed field/reason identifiers and, for array bounds,
the existing minimum or maximum. Mapped refusals also carry the exact canonical
schema-description guidance through the closed field described below.
The same outgoing projection validates those identifiers before construction.
It still excludes arbitrary messages, exception what(), paths and raw data.
The original generic refused code is retained; a malformed recipe is not an
admitted scientific edit and can be corrected with a fresh lawful request.

This does not attribute or weaken a separate retained-native-outcome fence.
After scientific work or uncertain publication, the original once-owned result,
inspection/Stop/Clear and no-automatic-replay rules remain authoritative.


### Live standard-footer sizing and shared activity ink

The connection dialog keeps the original EaElements.DialogButtonBox, its native
standard Ok/Cancel buttons, role dispatch and app styling. As in the original
WarningsDialog local footer override, only the owning dialog specializes its
footer. The original horizontal ListView measures its implicit width from the
button box's live natural contentWidth instead of the view's cached contentWidth.
Thus the standard Sign in with ChatGPT / Approve context label can change without
right-aligning its real action outside the popup. No hit target, synthetic accept,
extra delay or consent/offer behavior is introduced.

The shared working cue uses the actual Label baseline plus native tight text ink,
including the current label alignment/padding. The robot is fitted by its current
rotated natural ink bounds to the same fixed slot as the existing circular logo,
instead of permanently shrinking its upright ink by the full diagonal. Slot,
text placement, clipping, all three variants, rotation/reset and reduced-motion
guards remain shared between sidebar and status bar. Native rendered acceptance
is separate from these source changes.

A command activity still prefers an explicit purpose and validated structured
read/list/search actions. An unknown structured action or final command fallback
can show its retained literal command on the existing one-line, right-elided row.
It is display only: no shell parsing/execution or inferred purpose/outcome. With
no literal command it says Run command. Original status explanation, full literal
technical copy and canonical payload remain unchanged.


### Direct activity disclosure

The activity header now orders the truthful status icon before the type icon.
Every activity has its existing native main disclosure and a separate small,
muted native copy action at the far right, including while details are collapsed.
The copy glyph uses the type icon font size/color and original current-row,
canonical-payload clipboard guard and Copied feedback. Keyboard/disclosure and
uncertainty explanations remain native and truthful.

The main disclosure directly opens all retained details in one full-width,
rounded surface using the existing user-message contentBackground, radius and
padding conventions. One bounded vertical viewport contains the literal command,
working directory/output when applicable, readable activity/decision information
and the full selectable retained JSON. There is no secondary Technical details
or Original payload toggle. This supersedes the older nested technical layout;
no canonical payload or selectable literal is truncated or interpreted as HTML.

Sent attachment history is a read-only snapshot of the original filename and
byte count. Its former future-scope removal action and now-unused selection
listeners are removed. Pending composer attachment removal and explicit Clear
retain their existing selected-ID/grant behavior; history never revokes access.

The current Edi notice is an inline conversation ListView footer, with Edi as its
visible author and the exact current lastError in selectable plain text. It
replaces the former fixed label above the composer. It is not an assistant
message, retained history write or inference input; repeated updates replace the
one current notice, and the backend alone clears it. Existing tail-follow and
user scroll behavior apply. The same existing plan, question, trial and working controls also live in that
inline footer; their handlers, IDs and backend ownership are unchanged. The
composer area contains inputs and its separator only. The hidden-chat statusbar
working indicator is unchanged.


### Compact activity header extent

The activity copy action retains the original native ToolButton and icon/hover/
clipboard/ownership behavior, but uses a square natural extent equal to the
existing main disclosure's implicit text-line height. The original ToolButton
background has a toolbar-height implicit size even when hidden; that default
must not enlarge a compact conversation header. The real copy target fits the
same visible row rather than overlapping adjacent history. Existing message and
ListView spacing, details surface and glyph sizing are unchanged.


### Working cue capital alignment

The shared working cue follows the first IconLine convention: its vertical icon
anchor is the capital-H ink centre at the actual Label baseline, rather than the
whole working phrase's descender-inclusive bounds. TextMetrics uses that Label's
renderType, as required for matching the drawn text. Qt's Text baseline already
includes top padding and vertical alignment; no additional baseline offset is
added. The original padding containment policy re-evaluates against the capital
anchor, while accepted icon extent, robot ink/size/rotation fit, all animations,
clipping and both callers are unchanged. This source correction is not native
pixel acceptance.

Prior art: [IconLine.qml](../../../app/qml/Components/IconLine.qml), capital ink
centre and actual glyph baseline; [Qt Text updateBaseline](https://github.com/qt/qtdeclarative/blob/v6.11.2/src/quick/items/qquicktext.cpp#L382)
and [TextMetrics renderType](https://doc.qt.io/qt-6/qml-qtquick-textmetrics.html#renderType-prop).


### Hover and keyboard history copy

Activity copy keeps its compact native line-height target and permanent layout
slot, revealing its glyph on that line's passive hover or native keyboard/accessibility
focus. Opacity changes do not alter header width or height. The native copy action
uses TabFocus without stealing mouse focus/selection; unrevealed activations do
not write the clipboard. Main disclosure and canonical-payload copy are unchanged.

Sent user bubbles reserve a narrow right rail permanently, with the same small
muted copy glyph outside the top-right of the bubble and ordinary margins. The
passive hover region covers that bubble and rail, excluding unrelated empty
history space. The rail does not appear/disappear in layout on hover. A genuine
activation copies the exact immutable sent text once, including whitespace; it
does not export JSON, attachment bytes or an assistant response. Captured row,
text, payload, owner and lifetime are rechecked around the native clipboard call.
Feedback resets on replacement/reuse/text changes. Sent files remain read-only
metadata; pending attachment removal and Clear authority are unchanged.


### Sent-copy hover follows the native ancestor branch

The sent-user hover observer belongs to the existing message row, the actual
ancestor of the TextEdit, padding, file labels and copy control. Qt hover delivery
selects a leaf and then its ancestors; a separate overlapping sibling observer
cannot reliably see the text/copy branch. The passive, nonblocking row handler
uses its parent-local point position to restrict reveal and click admission to
bubble.x through the right copy rail and the row's vertical bounds. Unrelated
empty space left of the bubble does not reveal Copy. There is no reparenting,
input overlay, pointer grab or hover-dependent layout. Native selection/cursor,
TabFocus reveal, reserved rail, compact extent and the original clipboard
identity/lifetime/once guards remain unchanged. Actual rendered input and
clipboard acceptance require the normal native app vehicle.

Prior art: original activity-header ancestor HoverHandler and native TextEdit /
ToolButton handlers; [Qt handlerPoint parent-local position](https://github.com/qt/qtdeclarative/blob/v6.11.2/src/quick/handlers/qquickhandlerpoint.cpp#L174)
and [Qt hover delivery ancestor traversal](https://github.com/qt/qtdeclarative/blob/v6.11.2/src/quick/util/qquickdeliveryagent.cpp#L1088).


### Consent and detail bindings have one content owner

The technical context TextArea displays the dialog's existing live
`disclosedContextText` value, the same exact QString parsed by its human summary.
It no longer invokes the callback-capable context getter a second time from its
own text binding. The existing context notifier keeps that value live, and the
accepted-offer path still independently verifies the current exact context and
original owner before approval. No approval/currentness check, selection/copy or
sharing disclosure is removed or replaced by a stale snapshot.

The original native DialogButtonBox retains its real standard buttons, roles,
labels and accepted/rejected behavior. Its natural content width is the sum of
the actual buttons' implicit widths and native inter-button spacing, independent
of the ListView's laid-out width or implicit content feedback. Dynamic Sign in
and Approve labels therefore invalidate natural measurement directly. Both the
box content width and view implicit width follow this one natural measurement;
no fixed pixel width, enlarged hit target or delayed layout is introduced.

Every vertical-only ScrollView in this dialog and the unified activity-details
box owns an explicit content width derived solely from its already-explicit
viewport width and padding. The wrapped child follows that content width. This
removes the available/content/implicit-width feedback path while preserving
native vertical scroll, wrap, full selectable exact payload, horizontal AlwaysOff
and the original height/viewport bounds. Prior art is the shared native
DialogButtonBox/Button natural implicit sizing and original explicit viewport
widths; all popup/footer controls and unified details remain the same controls.

The four deprecated hash pointer/length overloads use QByteArrayView with the
identical pointer and explicit length, including the one-byte NUL separator.
Fingerprint/settings bytes, formats, resource accounting and scientific or
runtime policy behavior do not change. Source checks cannot certify native
Mac layout, binding-warning absence or one-click input; those remain real-app
qualification requirements.


### Chronological current Edi notice and human activity purposes

The assistant's current Edi notice is a bounded presentation fact, not a footer,
archive entry or model message. On the first publication of a new current error,
the panel retains one owner/text/canonical-row-ID anchor. Repeated publication of
the same error keeps that anchor. Its selectable Edi-labelled item follows that
canonical row in the scrolling list; subsequent messages appear after it. A
missing/removed anchor or empty history uses one scrolling header notice so an
orphan is never lost. Clearing the current error removes its presentation;
conversation/account/assistant retirement resets the anchor. No append to a
failed archive, inference input or secondary history store is attempted.

The native delegate Column preserves original message role/ID access and forwards
pool/reuse resets to the original AssistantMessage. Canonical model rows,
clipboard/report callbacks, navigation and reading/follow-tail rules remain the
original ones. Pending Plan/Question/Trial/Working controls keep their existing
handlers in the scrolling progress footer; the Edi notice does not live there.

Collapsed activity captions prefer actual supplied purpose/description, then
validated pinned CommandAction metadata. Known project-assistance/SKILL.md reads
use the existing bundled workflow identity; unknown shell intention says only
Run shell command, never a raw command prefix. Registered Edi tool names map to
short human action phrases; other categories use honest verb descriptions.
Captions do not claim success, inspect command syntax, invoke a shell or create
new provider fields. Literal commands, immutable details/canonical copy and
actual status/uncertainty remain unchanged.

The Preferences Add skill source button uses the full existing content width.
The redundant guide paragraph is removed; the original source settings,
FolderDialog tokens, enable/add/remove controls and their authority remain.
Prior art is the existing canonical messages model/row ID navigation and native
ListView header/delegate/footer composition, the original notice style and the
pinned structured command/tool metadata. Native chronology and rendered input
still require the actual app vehicle; source checks alone are not acceptance.


### Persistent native control surfaces and live context publication

Composer neutral round actions and the Clear/Usage header controls reuse the
original sidebar-hover surface token in both palettes: darker than the light
surrounding surfaces and the native translucent hover fill in dark mode.
Backgrounds remain present at rest; enabled hover glyphs/text use the existing
accent, including both model/effort labels and Usage. Disabled colors, checked
Show actions, native keyboard fill cue, action enablement, handlers and strong
Send/Stop surfaces remain. The accepted-size avatar adopts Send's contrasting
background/foreground with no border. No global palette or component library is
changed. Working progress gains the normal inter-item top gap only when its
independent working/presented state is true; parent visibility never depends on
the child's effective visibility, and no hidden gap is retained.

The dialog's exact context QString is synchronously refreshed through its
existing context notifier, owner and open entrances, rather than binding any
property to the callback-capable getter. Each refresh captures the original
component/assistant and its own presentation identity before reading the getter.
A synchronous newer inventory/context notification replaces that identity; the
old return cannot overwrite it. No timer, queued retry, notifier suppression or
stale snapshot is used. Initial/owner/open refreshes keep displayed bytes live;
the accepted handler remains unchanged and independently reads the real current
context, verifies exact offered bytes, original offer/account/owner/draft fences
and once approval. Failed projection clears only its own presentation and offer.
The source loader commits its state/digest before publication and unchanged
reloads return without notifying, so the display updater introduces no own
notification feedback. Native warning absence still requires a real app run.

Human captions additionally recognize only four exact whole app-guidance read
commands: the single workflow/refinement SKILL.md reads and the two-path cat in
either order, using the existing staged relative paths. No trim, tokenization,
quotes, options, substitutions, redirections, compounds, newlines or unknown
paths are accepted by this closed identity comparison. Structured read metadata
shares the same human workflow/refinement wording. Supplied purpose remains
preferred; every other unknown command retains the honest neutral fallback and
the exact literal stays in expanded canonical details/copy.


### Header gaps follow the visible composer action footprint

The header uses the same accepted three-quarter tool-button action extent as the
composer for Clear and the connected avatar's horizontal footprint, while their
accepted visual circle size and original native vertical targets/header height
remain unchanged. This removes the hidden side inset that previously widened
the visible surface gaps. Header RowLayout spacing is the original composer
half-unit spacing; each adjacent rounded background therefore has that same
visible gap, rather than half-unit spacing plus invisible full-size margins.
Usage left/right padding is the model pill's three-quarter unit. Signed-out
Sign in retains its natural text sizing, and native actions, keyboard order,
current-owner handlers, glyphs, palette, hover/checked/disabled states and circle
extent are unchanged. No global style or geometry override is introduced.
Native painted spacing still requires the real app; grammar is not pixel proof.


### Explicit Stop and current scientific inspection

The original sidebar/status Stop controls alone latch a requested official-turn
interrupt, including the original pre-ACK once/correlation path. Window
deactivation, pointer movement, typing, scroll/navigation and Show actions or
window presentation changes do not manufacture Stop. Genuine conflicting
project input settles only the captured original operation through its existing
refusal, partial-prefix or admitted-worker/report path. The same manual event is
not replayed. Destroyed owners, sign-out, protocol/transport and resource failures
remain failures; this policy does not promise that failed work continues.

The VM owns manual target classification in active and inter-action intervals;
the helper keeps exact private-device/replay rejection and local Close/Hide
cleanup. Its existing paced timer holds the same step while the original window
is inactive, under the unchanged original deadline. It never activates another
window or injects into an inactive application. Original focus and draft
ownership must survive reactivation; a lost assistant draft refuses that tool.

Original project-edited and unowned fit notifications still retire compatibility
plans and stale scientific state. Within the same approved owner/account/input
scope they do not retire official turn/history or relabel all activity as
interrupted. Writes using the old scientific receipt refuse. Only a genuinely
completed, retained inspect_project can capture full current state and establish
a separate receipt for subsequent operations. The old receipt is never updated
to new stamps; pending editors and late callbacks cannot inherit the inspection.
A further manual edit makes the new receipt stale again. Actual scope/account,
input or project replacement still revokes its original authority without
recapturing a newer owner.

Clear retires old authority immediately and lets real correlated work settle
before final conversation cleanup; it does not send a hidden AI Stop. The
original inference deadline, once replies, committed scientific state/Undo and
retention fences remain. No automatic Clear, retry, cap donation or import
recovery engine is introduced. The chronological notice retains full selectable
error text and its Edi accessibility ownership without a redundant visible
heading. Source reasoning does not qualify native app-switch/draft/pressed
receiver behavior or retention failures.


### Checkable assistant controls expose their actual accessibility state

The original activity disclosure and Preferences source toggle explicitly expose
Accessible.checkable and Accessible.checked. The composer Show actions eye and
the existing Details, technical-data and retained skill-selection toggles follow
that same convention: their accessibility flags bind to the actual control's
checkable/checked properties. The native checked binding and handler remain the
only state/action authority. Ordinary popup openers are buttons, and native radio
controls keep their original roles. No dimensions, ink, palette, enabled state,
keyboard behavior, Stop behavior or scientific permission changes with these
metadata bindings. Actual accessibility delivery requires native qualification.


### Explicit borderless assistant action backgrounds

The composer Add files, Show actions eye, model/effort, history navigation, Stop and Send custom backgrounds, plus header Clear, Usage and avatar circle, explicitly set border.width to zero. This states the accepted borderless-action intent without relying on Rectangle's default pen validity. A default width getter alone does not prove a painted outline. Original fills, hover/focus ink, dimensions, native handlers and accessibility metadata are unchanged; composer frame, Usage tracks, tables and dialog outlines retain their own styling. Native rendering remains separately qualified.


### Disabled Send and before-visible connection action labels

Disabled Send uses the same persistent neutral actionBackground as neighboring composer controls; enabled Send retains its strong contrast and the original disabled icon color remains. The original connection dialog prepares its standard Ok action label/enabled state on aboutToShow, following the original Diagnostics dialog lifecycle. Its full Sign in with ChatGPT / Approve context labels, standard button identity and role, existing onOpened live-context refresh and all consent/acceptance/currentness handlers remain. No new authentication action, label rewrite, geometry or theme is introduced. Native transient-label rendering remains separately qualified.


### Individual scientific app actions

The first implementation is ProjectViewModel's Structure Load, Create experiment, enabled Experiment Type selectors and Load data into a bound ExperimentViewModel. Native `load_structure`, `create_experiment`, `set_experiment_type` and `load_data` expose those same doors in normal and Show actions delivery. File authority is an immutable admitted ID; member authority is the actual current PVM/native member, with a result pin on the original input receipt before public model notifications. Replacement or automatic naming returns the actual new dataset ID. No provider path, generic QObject scripting, new importer or recovery scheduler is introduced.

Existing compound creation keeps its empty guard, typed recipe, normal atomic transaction/one Undo and visible per-control partial behavior. Shared app-owned snapshot IO and original visible load/current-member steps prevent scientific-reader divergence. The new calls preserve existing scientific members/metadata/explicit choices and each ordinary Undo. No-op type settles before navigation or input. Already measured targets refuse replacement. Native refusal uses closed app-owned action identifiers, never raw exception text. An actual applied input alone may advance its scientific/raw-data disclosure; selected files, project/account, skills and capabilities must still match the original approval. Late/retired callbacks preserve actual partial facts and cannot authorize or answer a newer owner. Normal mode requires no widget geometry; Show actions uses actual group/member controls and the same original one-shot picker token. Pending/retired callback owners remain charged until actual release. Native/compiler/input delivery and dedicated-package qualification are separate evidence.


The original type selector rebuilds settings for the selected type; wavelength or linked-phase scales can be reset. Successful actual replacement reports the fixed `experiment_type_settings_reinitialized` diagnostic and current member/type/links. An equal-type no-op does not report a reset. Guidance requires inspection and reapplication of explicit supported values through the original parameter controls, without pretending this action preserves all experiment configuration or silently reconstructing it.


Original file/creation inputs now receive the closed Edit's typed applied result directly through LivePreview before any Applied trace or edited/publication hook. No post-preview row lookup supplies that identity. A later failure retains actual applied/retired/Undo facts without pretending publication completed. Individual-action terminal preparation reuses actual phase IDs and bounds unknown result/diagnostic IDs by their full escaped JSON spelling, including the nested response text and app schema/code/refusal variants. Existing caps, lawful names and strict terminal checks remain unchanged. Only the four new tool declarations use the exact public canonical schema spelling; old tool declarations and requested-versus-advertised equality remain exact.


### Individual-action parsed identities are admitted before Edit

The original Structure/data reader result and original Create/type names and phase links must fit the existing assistant result identifier bound before an individual assistant input reaches Edit or Undo publication. A prearmed individual input opts into this check and keeps a fixed refusal latch; manual and compound readers keep their existing behavior. Structure Load checks its already parsed native name; Load data checks its already parsed replacement after normal name-collision handling; Create/type checks the exact generated names/links. There is one original parser and no rename, truncation, larger cap or rollback. Unsupported representation returns the existing closed unsupported_input/file_id (or project/experiment) refusal with no scientific edit, preserving the original supplied bytes and ordinary manual name domain. Final-result and encoded-terminal checks remain defense in depth; callback retirement never upgrades the refusal to a write or authorizes another owner.


## Retention first cause and refused Send presentation

A retained native outcome remains fenced until its existing explicit lifecycle resolves it. Native completion, disclosure refresh and bound dynamic-item publication retain one app-local fixed first stage, exception class, role bound and factual applied/published/retired markers before notification/cleanup. No exception text, command, JSON, file/path/account identity or scientific payload is logged or sent; a false history-retention result is reported as a refusal, not guessed to be a capacity or storage cause. Later cleanup cannot replace the first marker. Existing successful explicit discard or fresh thread clears that local marker with the original retired ledger. Diagnostics grant no admission, retry, recovery or larger budget.

An explicit blocked Send uses the existing VM refusal and reveals its existing chronological selectable notice. The draft, IME, pending attachments and ACK owner are not consumed, the archive is not appended while fenced, and no approval dialog is advertised as a repair. The notice stays at its original emission anchor; revealing it does not fabricate a model message or relocate chronology. A later native case must capture the first actual stage before attributing a post-fit/import retention failure.


### Directory enumeration uses the operating-system name contract

The original result/export/report and local-skill walkers retain their existing closedir-owning unique_ptr and pointer-sized ordinary function-pointer deleter. A file-local explicit pointer type avoids importing function declaration attributes into template arguments; the result metadata charge uses that exact owning type. The operating system supplies a NUL-terminated readdir name, as already relied on by the local-skill walker; the [readdir documentation](https://man7.org/linux/man-pages/man3/readdir.3.html) explicitly warns against deriving its name domain from sizeof(d_name). Determine its length without assuming that sizeof(d_name) limits a returned record, and admit the existing result-leaf or skill-ID length before constructing a byte-array view/copy. No record parser, renamed name, larger limit, changed filesystem identity rule, warning suppression or new ownership framework is introduced. Actual compiler warning elimination is separately qualified.


### Explicit command goals use existing typed presentation metadata

Command headers prefer actual supplied purposes and structured operation captions. A single existing unknown commandAction may additionally carry a supplied goal in its exact first script line: `# Edi purpose: ` followed by bounded valid Unicode prose and an actual newline. The display reader inspects only that bounded typed command prefix, not quoted payload.command, later lines, nested wrappers or shell syntax. Invalid, missing, multi-action or unsupported declarations keep the original honest fallback. Existing native-purpose limits apply; control/bidi text, malformed Unicode and trailing backslash refuse presentation. This is PlainText supplied intent, never verified meaning, status, success or permission. Status remains independent, and the retained canonical payload, history, clipboard, row identity and disclosure remain exact. The existing developer/skill instructions require this only for newly authored hash-comment-capable shell scripts; they never rewrite argv, retained commands or unsupported programs. No runtime protocol, parser, execution route or model call is added. Provider preservation and model compliance remain separately qualified.


## Standard action ink and wrapped details ownership

The connection and failure dialogs keep their existing standard buttons, roles and native
EasyApplication delegate. Local font-relative padding surrounds every standard action's
content; the footer measures their resulting natural extents. A label's advance is not a
promise that its painted ink fits an unpadded button. Sign in, Approve, Cancel and failure
acknowledgement retain the original callbacks, fonts, rendering and offered-context fences.

The message's single wrapped technical viewport decorates an explicit Flickable, following
Qt ScrollView's existing Flickable support and the app's TextTab scroll ownership. Only that
Flickable owns content size: its viewport width determines the fields' wrap width, and the
fields' natural height determines vertical content extent. The ScrollView no longer writes
content size back through its implicit-content synchronization. The original bounded height,
vertical native scrollbar, literal/selectable details, canonical copy and pooled-row reset
remain. Native ink, scrolling and warning-free runtime acceptance are separate qualification;
source and grammar checks alone do not establish those outcomes.


### Composer toolbar breathing room

The existing composer Column keeps its original file/text spacing and gains only a
natural spacer before its bottom toolbar. Together with the Column's two adjoining
spaces, the text-to-toolbar gap matches the same Column's existing top inset. The
composer's implicit height continues to follow its contents. No input, attachment,
IME, Send, Stop, button sizing or keyboard behavior changes.


### Whole-turn working motion and status Stop extent

The existing agent_active state owns the working cue for the whole official turn,
including pending question/plan presentation. Presentation visibility no longer
chooses a new variant or resets the cue between tools. The circle, the robot and the EDI logo turn alike, by one
definition, AssistantSpin (2026-12-20), which the voice button's spinner uses too; the robot is the app bar's own icon, scaled
to its larger side and never clipped. They and the app-bar robot reuse the original
EA SplashScreen/Edi branded motion:2160 degrees in2000ms, OutInElastic amplitude1
and period0.3. These curves run through the existing native scene-graph
RotationAnimator, whose easing property accepts the original curve. The inline robot keeps its accepted upright ink size and optical
center. Its reserved layout envelope is the fixed safe diagonal of the icon circle;
no live QML angle or per-frame rescaling is needed, so GUI-thread work cannot stall
the rotation merely by preventing an angle-binding update. The actual icon circle
and the surrounding rotation envelope are distinct extents. The app-bar columns glyph stays stationary while the retained robot
timeline continues behind it. Reduced motion still stops and resets rotation. Each target resets only from its own
Animator stopped handler, after Qt has synchronized back its rendered angle, and
only while the original current animation remains disabled. A source-property
notification is not ordered against that synchronization.

The original status Stop receiver retains a circle independent of its square ink;
its current peer sizing with the speed control is specified below. Native foreground/background functions, actual
canCancel, pressed-slot retention and the same explicit cancel handler remain.
There is no new backend state or cancellation path, or promise that animation
continues while the operating system suspends rendering. Genuine frames and native
input remain separate qualification.

The shared AssistantWorking component owns icon selection for both the panel and
status bar. Its initial choice is random; subsequent changes choose one of the other
two icons on a component-lifetime cadence independent of requests or presentation.
Each change schedules the next deadline randomly between 30 and 58 seconds. Linear,
idle and reduced-motion cues change at that deadline. An active elastic cue waits
at most its remaining 2000ms cycle, keeping the nominal change interval within the
requested 30–60 seconds. (Since 2026-12-20 every cue is elastic.) The pinned Qt OutInElastic amplitude 1/period 0.3 curve has
its fastest spin at the cycle boundary. A clock anchored at RotationAnimator start
schedules that boundary without reading its unsynchronized QML rotation property.
The infinite render-thread animator remains in place; only a change between linear
and elastic curves restarts it. Switching between the two elastic assets leaves the
same animation running. The pending switch rechecks the same start-clock phase
when its GUI timer fires. It accepts the first 32ms after a cycle boundary; a later
callback seeks the next boundary while the original switch deadline remains
open. Each cadence also sets an absolute latest switch time 60 seconds after its
start. A peak wait is clamped to that deadline, and the first callback at or after
it changes the icon without another retry, even if it missed the peak window.
This deadline fallback does not claim peak alignment. An idle, static or linear
cue may change immediately. Timers follow ordinary GUI event delivery, so
suspension or a blocked GUI can still delay the visible change; recurring late
callbacks cannot perpetually rearm the peak wait.

Elapsed text starts at 0s for each actual agent_active period, updates in whole
seconds, and uses minutes and remaining seconds from 60s (for example,
1m 56s). The label and accessible name
share the same translated text. Elapsed timing does not choose an icon, restart its
cadence, or infer progress. Existing assets, optical layout and reduced-motion
rotation reset remain unchanged.


### Native response maximum includes closed outgoing metadata

The existing native result reservation keeps its raw outcome/row maximum, including
synthetic refusal padding. The separate response-specific maximum also
includes the exact canonical schema and longest closed error code that the actual
Result projector may add. Both use the same schema and code declarations. Otherwise
a read result can fit its own raw maximum but exceed the response role solely because
projection adds metadata inside the escaped response text.

The existing Qt encoding and inclusive joint reservation still own raw maximum,
projected/encoded text, response and retained terminal roles. Added metadata backing
is admitted before growth; no capacity ceiling, result field, schema, tool behavior,
first-failure evidence or ownership policy changes. All existing edit, fit, inspection,
input and save response-bound consumers use the corrected common maximum.


### Omitted native Save destination follows the current owned project

The original Session needsSaveAs predicate owns the destination default shared by
normal and Show actions saving. With a genuine current owned directory, omitted
destination chooses the existing current Save path and ignores an unused suggested
fresh name. It preserves the actual project name/path and does not open Save As.
Explicit fresh still uses the original one-operation destination chooser; explicit
current without an owned directory still refuses. Without an owned directory,
omission keeps the existing fresh-name Save As flow and its required basename.

Only destination selection changes. Argument closure, original owner/currentness,
physical source/publication proof, worker admission, cancellation, once delivery and
factual committed/reopened/active results keep their existing implementation.
No pathname supplied by the model becomes filesystem authority.


### Observe owner-thread work before changing disclosure caching

The existing 200ms assistant poll continues after a turn; sync and notification can
rebuild project context and recapture enabled skill sources before unchanged-value
comparison. Existing revision/configuration identities do not establish unchanged
external source bytes. No new cache or slower timer is substituted for authoritative
Send, approval or tool checks.

An opt-in Qt debug logging category, edi.assistant.elapsed, observes only the original
poll/sync/notify/context/skills boundaries with monotonic elapsed nanoseconds. Each
stack-local observation emits a fixed stage and duration on return/unwind, holds no
QObject/project/payload and cannot throw into the original caller. Nested observations
include their children and are not additive CPU totals. The category is disabled by
default; no timer, counter, profile store, runner, model operation or public API is added.
Existing Main monotonic/native-frame observations can correlate these intervals with
actual input/render gaps before a narrowly owned caching correction is chosen. Source
redundancy does not itself prove the owner's elapsed lag or a responsiveness fix.


### File-load cue is presentation rather than device input

The shared pointer sequencer has one narrow file-load cue: current target geometry,
movement and visual press, with no device/key/clicked/file-dialog dispatch. Its original
receiver/currentness checks still fence completion. Afterwards the existing PVM file
admission/import owns actual consumed/applied/published facts and ordinary Undo. Manual
Load opens its original dialog; parameter/free/relation controls retain genuine input.
Original URL/FD/content proof and approved reader bytes follow ADR0017. A visual cue never
claims that a Load button handler ran, nor proves scientific success.


### Original input proof lifetime and cue refusal

The original selected-input and acquired-input entrances share non-inheritable
descriptor duplication: POSIX close-on-exec duplication or a non-inheritable Windows
handle/CRT descriptor, with refusal when it cannot be established. The same rule
covers their verification and directory-read duplicates. A later runtime exec must
not inherit an original-input read capability.

Acquisition reserves proof backing before growing its vector. Local proofs are
destroyed before their origin and path preparation charges are released; successful
adoption still explicitly transfers those roles to the selected-input owner.
A still-current Load target records an unavailable original before either initial
cue admission or later cue rejection can publish a generic control refusal. A retired
target keeps its own retirement result. Compiled instructions describe the same
visual-only assistant cue and original manual system dialog.


### Sent-file delegate width lifetime

The sent-file Repeater delegate measures against its named original Flow owner rather than dereferencing its transient visual parent. Removal or pooling can detach a delegate before destruction. The stable owner gives the same live width and wrapping limit throughout that transition, without adding implicit-size feedback, changing attachment history, or affecting pending-file removal. Other message widths belong to statically parented children; this change does not introduce a general layout wrapper or geometry override.


### Natural visible category continuation

Visible parameter requests reuse the actual suitable live category and name/variability state instead of clicking Reset for every requested row. Only conflicting name or variability filters require the original Reset button; category changes use the existing offered selector, while cell rows remain unfiltered. Actual row scrolling and native checkboxes remain. The Free/Fixed header can serve any consecutive uniform requested category block only when its displayed eligible original members equal that complete requested set; the prepared receipt retains the exact members and partial/uncertain prefix. A subset, mixed flag, dependent/read-only member, replaced owner or changed filter cannot broaden that authority. Background flags use these same Analysis controls, and explicit position-derived naming reuses the original Experiment button. No new presentation restoration, context-menu workaround, input helper, scientific executor or navigation framework is introduced.

A live non-cell name/variability filter that already shows the requested original member is suitable and is reused; hidden/conflicting rows use the existing Reset and offered category controls. Cell rows retain the unfiltered presentation. Explicit standalone position naming checks equality before page/focus/filter/input changes, so an unchanged table creates neither a decorative click nor Undo.


### Follow streamed geometry after native positioning

The conversation retains its existing coalesced tail request, but also requests it after the actual message and footer Columns complete child positioning and when the viewport height changes. Before positioning at the native ListView end (including its footer), the callback resolves pending view layout and rechecks follow ownership; an ongoing gesture, pressed scrollbar or deliberate history/Details navigation is not overridden. The existing keyboard scrollbar end-state check remains unchanged. This closes the ordering gap between a streamed model change and its later wrapped-row/footer geometry, without pinning or duplicating the working cue. Text, Markdown, row identity, terminal/Stop handling and the original motion remain unchanged. No text prebuffer, typewriter, artificial wait, timer or new streaming controller is introduced. This scheduling correction does not establish the cause of GUI-thread or network stalls; measured responsiveness remains a separate question.

Report navigation guidance uses the existing user-click `[Open Report page](edi:report)` route above, not desktop/CUA app-name discovery or selection among installed bundles. The native fit description, runtime instructions and bundled project skill name that same route. Offering a link is not an automatic page-open receipt, generated/saved report, result certification or historical-project view. AssistantPanel's original current Session/reportPageEnabled guard and AppState Report navigation remain unchanged; no report tool, app chooser, controller, path grant or report generator is added.


### Web activity subjects from original runtime metadata

Web activity headers retain explicit supplied purpose/description first, then use the pinned app-server WebSearchItem action: search query/queries, openPage URL, or findInPage pattern/URL. An absent action can use the original item query; unknown or unusable action fields keep the existing generic web caption. These are supplied action subjects, not verified results or an assertion that web access is enabled in every runtime configuration. The existing single-line normalizer, PlainText label, elision, truthful status and full literal Details/copy payload remain unchanged. No URL is opened or query executed by this presentation. This extends the original activityCaption/activityDescription projection without changing provider tools, policy, transport or history.


### Larger status action circles with independent Stop ink

The speed and Stop controls extend the original status activity sizing above. Both
use one local circle/target extent: the larger of the actual working icon extent
and the existing theme button height, bounded by the actual status-bar height.
Their opaque, borderless fill remains the composer's contentBackground, and the
original width reservation accounts for the enlarged targets. The speed label
uses the normal theme font size for every offered multiplier. The Stop square
keeps its existing separate theme font size; enlarging the circle does not enlarge
that ink. The working logo/robot size, original motion, hit/action identity, native
hover/disabled foregrounds, accessible labels, menu, live pacing and cancel receiver
remain unchanged. Native rendering is not established by this source-only change.


### Status circles match the actual sidebar Working logo

The owner's later visual ruling supersedes the larger themed-button sizing above.
Both status speed/Stop circle diameters now equal the shared AssistantWorking
iconExtent: the EasyDiffraction logo SVG fills that extent in the original sidebar
working cue. Neither the robot's diagonal reserve nor theme button height enlarges
the circles. Speed text and the small Stop square scale independently within that
same circle; composer contentBackground, native foregrounds, actions, accessibility
and live pacing remain. Working motion and glyph size are unchanged.

When fit and assistant groups coexist, the assistant's reserved area starts with
the original fit rule's border width, height and color, with fitArea.spacing on
both sides. Existing status-width accounting includes that reservation. No fit
values, scrolling, animation, cancellation authority or status lifecycle changes.


### Status outline and leading result gap (2026-10-19)

The Stop outline uses the original status top-rule appBarBorder binding,
original theme borderThickness and ThemeChange, inside its unchanged circle.
The fit's clickable outcome keeps all original padding, hover frame and hit area.
Only the original separator/outcome pair now shares a local Row whose spacing
subtracts the outcome's leftPadding. This makes separator-to-icon layout spacing
equal the existing assistant icon-to-separator fitArea.spacing instead of adding
click padding to that gap. The same single compensation is subtracted by
widthWith while the outcome is shown; all other fit spacing, values, status
widths, circle/glyph sizes, menus, receivers, Stop and live pacing stay unchanged.


The owner's later immediate-text ruling removes the speed button and its menu
from this status bar entirely. Their width reservations and bindings are removed;
the original Working cue and Stop receiver/manual-takeover state stay. Stop keeps
the actual sidebar-logo circle extent, small proportional square, content fill
and the top-rule outline above. This UI unit does not yet remove the C++ speed
API/plumbing; the separate coherent immediate-text/no-speed unit retires those
before the next complete build. No hidden speed-control UI remains here.


The immediate-text successor now removes the remaining action-speed property,
signal, menu ownership/pause hook, input-helper multiplier and RemotePointer
scaling as well. No hidden speed state remains behind the removed selector.
Pointer/click/navigation retain their original fixed presentation durations;
form/search drafts appear in one replacement and scientific text uses the
ordinary setter after its control cue. This completes the earlier UI-only
removal without changing Working animation, Stop, scientific timing or deadlines.


### Stop surfaces: separate sizes, shared borderless colors

The message-box Stop follows the FIRST AssistantComposer Send action: the full
composer.actionSize circle and matching icon size. The status-bar Stop keeps
the Working logo's physical diameter and its existing proportional square.
Both Stops use Send's borderless color rules: enabled black/white theme fill,
accent blue fill on hover/down/visual focus and contrasting icon color. The
disabled fill uses the original sideBarButtonBackgroundHovered action background
and each control's disabled foreground. Send itself is unchanged.

This supersedes the earlier common logo-size/border treatment for composer Stop
and the status-bar outline/content-fill requirement. The two original cancel
receivers, control identities, enabled/visible and manual-takeover rules, keyboard
and accessibility, hit/layout slots, spacing/separators and Working animation
remain unchanged. Only paint differs; no new component or lifecycle is added.


## Shared Agent working wording

Prior implementation: AssistantWorking supplies the same busy label to StatusBar
and AssistantPanel, with its accessible name bound to that text. Its label is now
"Agent working...". This changes wording only; busy state, animation, layout,
visibility and cancellation ownership remain the original shared implementation.


## One-hour new inference-operation budget

Prior implementation: CodexAgent::beginOperation preserves the earliest
remaining total budget, and its original owned human/native wait accounting
keeps control/EOF/revoke deadlines independent. New inference operations use
3600000ms (one hour); idle, sign-in, control/revoke deadlines and all finite
byte/count limits stay unchanged. No running role is renewed, and this is
neither a provider-token lifetime setting nor a week-long operation promise.


## Completed generic private reasoning is not display history

FIRST is ADR0055 generic_item/generic_release_settled and the original public
archive owner. Completed private reasoning never creates a chat/activity row,
clipboard/export body, file grant or scientific/native input. After all item
frames unwind, its unused body can therefore release while the bounded actual
ID/type/final membership remain. Already-final private body equality is
explicitly narrower; public/native/user/agent outcomes and unfinished reasoning
retain their original exactness and budgets. The original stateless Responses
opaque continuation is a separate owner and is not changed here.

The fixed replacement header and construction overlap are pre-admitted, fully
charged in the existing aggregate, and released only through original current
transport accounting. This removes one avoidable retention owner; finite byte,
item, event, wire and history limits remain real. No private text is copied into
public history or a summary/cache, and no UI/state/authentication/recovery claim
or automatic replay follows from this source change.


### Mapped-structure refusal carries its canonical recovery guidance

FIRST is native_mapped_structure_schema's existing closed schema description,
the typed RecipeRefusal and the native outgoing Result projector. The provider
receives projected fields, not arbitrary result.message or exception.what(). The
former field/reason-only mapped refusal could therefore hide the already written
canonical correction guidance at the point where the model needed to recover.

The existing schema description is now one immutable app-owned declaration shared
by the offered mapped schema and a refusal_guidance result field. This is the same
canonical spelling authority, not a permissive alias layer or another field map.
One native helper adds the same field/reason/bound/guidance in synchronous argument
refusal and asynchronous candidate preparation refusal. The closed projector
accepts only that exact guidance with a refused mapped_structure result and no
reported applied/published/adopted/complete/uncertain effect. It still excludes
arbitrary messages, exceptions, input values, paths and provider text.

The local guidance owner is admitted before construction in both refusal routes.
The prework creation maximum includes that exact full declaration, so original
outcome/row/escaped-response maxima cover it before worker admission. Projection
admits the fixed field's extra Qt owners using the existing result-field pattern.
The original exact encoding, writer/decoder/response roles and inclusive caps
still refuse exhaustion; no cap, synthetic free headroom or new schema cache is
introduced. The maximum template is a size superset, never a projected refusal or
recovery authority itself.

Actual tool instructions and project-assistance retain the task and admitted
inputs, inspect fresh state and correct a proved-prewrite schema mismatch within
unchanged no-project/current-empty authority. They do not stop merely because a
schema mismatch occurred or call it unsupported science. Missing scientific facts
still need a focused question. No automatic mutation retry, partial/uncertain
replay, scientific remapping, permissive aliases, currentness/once relaxation or
new account/session authority is introduced. Strict schemas, oneOf alternatives,
validators, units, occupancy/ADP semantics and original creation controls remain.
Source and bounded-role reasoning do not establish weaker-model/native recovery;
independent refusal/delivery/resource gates and actual provider work remain needed.

The same owning instructions now require evidence or an explicit assumption for
new numerical starts, preserving actual supplied/current accepted/fitted values
and known-wavelength anchors. Sample/tutorial recognition is not evidence. A
delegated whole eligible uniform category is planned as one complete set_free
array, allowing the existing exact-membership Free menu route; explicit subsets,
array order, no-ops and separate-call semantics remain. No grouping implementation
is changed or alleged faulty without a proved source cause; no example or
scientific parity baseline is edited. Actual model choices and rendered menu
delivery still require independent observation.


### Supported refinement continues without an unavailable alternative trial

FIRST is refinement-strategy's existing ordinary live-fit/eligible-fit-Undo
policy and its shared-ADP candidate paragraph. Requiring a retained checkpoint
trial while the offered operations establish no general checkpoint bank was a
capability contradiction. Alternative comparisons now require actually offered
trial/restore operations and a proved complete starting state. Their absence is
reported as a limit on that comparison, not a reason to stop otherwise authorized
supported staged refinement or ADP assessment on the accepted live state. An
unrestored rejected state remains a real blocker; no restoration, isolated trial,
accepted-best result or new operation is fabricated. Live ADP changes retain their
actual effects and ordinary Undo limits.

Scientific justification, confirmed co-occupancy, user no-sharing constraints,
uncertainty/covariance and physical validity still decide supported shared-site
treatment; high uncertainty alone does not impose an equality. Routine delegated
work needs no new preference/approval, while genuinely new chemistry or scope
conflicts still require clarification. Preserve the actual established mixed-site
fractions, replacing the illustrative numerical split with no material-specific
rule. Tutorial/scientific parity references remain untouched.

The changed project-assistance and refinement-strategy bodies carry their owning
versions and exact complete SHA-256 in the existing skills/index.json. The prior
private669 proposal omitted that required index bond; this complete successor
repairs it explicitly. Index identities/paths/capabilities/references and every
other skill entry stay exact. Runtime's existing catalogue and manifest validation
remain fail-closed; no implicit build-time correction or weakened hash check is
assumed. Original refusal-guidance/resource roles remain the complete669 design.


### Mapped refusal guidance excludes actual positive operation outcomes

FIRST is the existing Result refusal_guidance contradiction guard above and the
ordinary save/edit/creation/fit result owners. Exact canonical guidance is not
enough when the same result also claims this operation committed, saved, reopened,
activated its saved owner, removed a member, completed presentation, converged a
fit or settled requested steps. Those claims contradict the original prewrite
mapped-schema refusal recovery contract, even when a separate applied/adopted flag
is absent or false. The fixed condition now rejects these existing positive
operation facts alongside applied/published/adopted/complete/uncertain.

This is a finite extension of the same borrowed-value guard. It adds no output
field, recursive validator, payload owner, schema, numerical cap or new retry path.
The canonical guidance, enum mapping, both original refusal routes, prework
maximum/row/escaped-response reservations, lifetime/currentness/once and actual
scientific validators stay unchanged. A contradictory source fails before closed
projection/encoding and does not become a proved-prewrite recovery instruction.

Keep observed context separate from operation effects. completed_existing records
which existing-owner route was selected before population and is not alone proof
of a write. calculation_pending can describe an already calculating live project.
Atomicity, request retirement, missing objective, reader counts and nested current
context summaries likewise do not themselves claim that this refused operation
changed science or completed. Their existing field validation remains; none is
blanket-rejected or recursively reinterpreted. Actual reported positive save/edit/
fit/progress flags above retain their original meaning and cannot carry recovery
guidance for a prewrite mapped refusal. No gate assertion is weakened, and source
reasoning is not a native/provider/runtime/resource qualification.


### Native starting defaults and visible relation reach diagnostics (2026-10-21)

The prior native create_cwl_project description, thread developerInstructions,
project-assistance and refinement-strategy permitted newly chosen numerical starts
from a stated assumption. For unspecified optional numerical starts, that could
import a tutorial/sample constant despite the ordinary app already owning the
default. Those same existing surfaces now require retaining actual native defaults,
without hardcoded scientific numbers or sample branches. Complete recipe required
operands stay strict: use an actual default established through offered native
context/actions or the supported individual path; report a missing default rather
than invent one. A required wavelength/calibration fact still needs genuine input,
calibration or user evidence, never a factory placeholder. Preserve supplied/accepted
values and actual later authorized experiment fit/calibration results. The existing
background strategy and user operands remain exact; no scientific default, schema
or tutorial/parity reference changes. Skill body versions and index SHA bonds move
together (project-assistance 1.5.52; refinement-strategy 1.2.17).

The original visible add_relations and edit_relation paths both reach the same
widget_reveal_parameter. That helper's explicit no-viewport/unusable/exhausted and
hidden-control-outside-scrollable-viewport refusals used a local message which the
closed outgoing Result projection intentionally omits. An exact private per-run
flag now records those reach branches before normal refusal settlement. Only an
incomplete relation result with that flag emits the existing closed
action_error=control_unavailable and action_field=relation pair. This describes
reach failure, not backend expression validation or constraint activation. Preserve
actual partial steps, receipts, currentness, Undo and once-only settlement; no
scientific fallback, mode switch, retry or new output vocabulary is added. Other
failures are not reclassified merely because they have a message.

The additional append-sequence pair is admitted before work through the existing
result_extra role: maximum of its fixed JSON fragment and four QJsonValue owners
plus UTF-16 key/value bytes. Existing edit_relation already admits these fields in
its relation_extra ceiling. Original outcome, row, doubly encoded response and
maximum metadata/ownership paths consume that same ceiling without a raised cap.
The run flag is included by existing sizeof(NativeWidget) preparation/retention.
No arbitrary message or new path/object payload enters the provider.

The observed viewport failure itself remains unresolved. The source selects a
viewport using nominal vertical center bounds while actual input checks window
and ancestor clipping/enabled/visibility; the precise original failure geometry
was not captured. No geometry rule is changed on that inference. Follow-up must
capture the actual failing branch and retained control/group/viewport, clipping,
row and step facts in a separately authorized local diagnostic vehicle, preserving
the original sequence and genuine controls. Static diagnosis is not a native
reproduction or regression qualification.

Authoritative post-save scientific reporting uses the existing native inspection
path: compare relevant accepted pre-save fitted values/uncertainties against
authoritative current values after saving before quoting final scientific
numbers. Disclose material rounding or undetermined parameters only when
observed; if unavailable, qualify the scientific numbers without fabricating
verification. Ordinary successful saved/active facts still mean Project saved.
No reopen, repeated save, generic presentation warning or completion obstruction
is introduced. ProjectViewModel::save's existing adopt_saved_values readback
policy (ADR-0017/0037), serialization, rounding, science and Save lifecycle remain
unchanged. The supplied narrative alone establishes no actual owner value loss.

The existing default-off edi.assistant.widget.lookup category now also snapshots
these exact original relation reveal refusal boundaries. A fixed local snapshot
distinguishes absent/unusable viewport, original reveal budget and hidden-control
branch with target/group/title/viewport/row geometry and count/current-index facts.
It examines at most eight original parent links for at most two clipping ancestors
and emits at most nine fixed records per refusal. No model getter, scientific
string, QObject tree enumeration, new provider field or logging framework is used.
Original short-circuit evaluation and reveal counter increment occur once.
Exceptions leave the ordinary refusal intact; exact receiver/run/record/receipt/
generation/account/helper fences stop logging/continuation after a successor.
QPointer target captures survive callbacks; no target is dereferenced after log
delivery, and its loss still settles the same original owned refusal. This is
bounded local diagnostic evidence instrumentation, not a geometry correction or
an observed reproduction.

Instructional Draft/Confirm distinction (2026-10-21): the prior
project-assistance Show-actions paragraph and native add_relations description
called a new Draft a disabled row and omitted Confirm. Both now describe the
existing model-local unsaved Draft: manual Add intends enabled=true, while
native preparation retains the complete supplied ID/expression and exact enabled
flag, including false. The original Confirm cues/calls one ordinary validated
commit with receipt/readback; no blank backend declaration, scientific keyboard
path or later toggle substitutes for that commit. Existing committed disabled
rows keep their ordinary enable toggle and explicit source false remains exact.
Draft preparation is not a scientific Undo step. The unpublished skill version
is retained with its explicit updated index digest. No runtime/geometry fix is
implied by this instructional correction.

Mapped required-field guidance completeness (2026-10-21): the prior shared
mapped_structure_guidance description/refusal listed corrected key spellings
but omitted required root/site fields, including wyckoff_letter. The same
existing code-owned constant now lists every required root, space-group, cell
and site field and both isotropic/anisotropic ADP alternatives from
native_mapped_structure_schema, matching unique IDs and required array membership.
A required key remains required even where the schema admits an empty string;
no Wyckoff letter or scientific value is guessed. The offered tool schema and
current refusal, not staged skill files or workspace searches, own API shape.
Closed validation, aliases refusal, original scientific evidence and actual
prewrite/current-owner/no-replay restrictions stay exact.

Schema description and both synchronous/asynchronous refusal routes reuse this
single constant. Existing static ASCII/no-escape proof, exact typed identity,
known refusal reason and positive-effect contradiction guard remain unchanged.
All wire/Qt-owner/projected/row/doubly-escaped wrapper preparation already derives
from this constant's size; no hardcoded prior length, new field/type/path protocol,
cap increase, generated CIF or scientific fallback is introduced. The full
required schema and original validator remain authoritative for types, limits
and scientific validation; this hint does not supply missing evidence or prove
model recovery, native setup, the viewport regression or task completion.

The FIRST project-assistance complete-action paragraph also incorrectly began
with only selected CIF/measurement IDs. It now names the actual alternatives:
a genuine cif_file_id OR complete scientifically mapped mapped_structure, plus
genuine data_file_id. Canonical space_group keys and matching site/ADP IDs route
to the offered full native schema/current hint, including required Wyckoff field
presence without guessed letters. This is strategy routing, not a second schema
implementation or a claim that staged skills contain the full tool contract.
Project-assistance advances to 1.5.53 and its explicit index version/SHA follows
the exact body; prior Draft/default/post-save guidance remains intact.

### Held native Draft presentation continuation candidate (2026-10-21)

Manual constraint Add creates/syncs its model-local Draft, then requests
focus; ConstraintsGroup's original handler first calls DataTable.revealRow,
which forces layout/positions the exact row before focus. Native Add instead
begins its complete Draft, prepares its immutable commit and immediately
recurses into Confirm reach in that same completed-callback stack. Original
alias post-edit and constraint post-commit paths already yield through the
owned 500ms presentation continuation. Qt's ListView contract permits model
updates/delegate layout to remain pending until frame work; forceLayout applies
outstanding layout in both actual Qt6.11.1 and6.11.2 implementations.

A held minimal candidate replaces only native post-Draft immediate recursion
with that existing 500ms owned presentation continuation. The original request,
project/window/account, constraint model, exact Draft identity, immutable commit
and row/field must still own the return. Its local/Qt closure roles are admitted
before scheduling with the existing callback_bytes sizeof-based accounting.
It then invokes the same original Confirm/reveal path; it adds no focus change,
force-layout primitive, geometry rule, scientific setter, timer framework,
interval tuning, retry or alternate backend. Draft preparation remains local,
not a scientific step/Undo; Stop/manual takeover uses unchanged exact-Draft
cleanup and old callbacks cannot act on a successor.

This source asymmetry is not proof of the owner's actual viewport cause. The
original genuine869 base run must identify whether failure precedes Add, follows
Draft insertion or reaches Confirm before this candidate can be elected for
application/review. A pre-Add failure cannot be repaired by this continuation,
and one existing 500ms interval is not a guarantee that arbitrary hidden/disabled
geometry becomes valid. No original-control visibility/identity guard is relaxed
or success claimed without actual native evidence.

### Application after genuine post-Draft refusal (2026-10-21)

The independently executed original Main869 case on clean ce8d reproduced the
reported partial six-step relation failure. Existing diagnostics identify
viewport_absent at constraint row0/field1, after native Draft preparation and
before Confirm: the new row delegates were absent and the fallback table was
visible but disabled. The original call was not retried. Full current17 and
historical17 before/after maps stayed equal and all owned host processes closed.
This establishes the held candidate's application precondition.

Apply the reviewed owned presentation continuation while preserving all existing
control/currentness/once/commit checks. Exact candidate C++ passes its original
owning compiler syntax context. The failing ce8d artifacts and build identities
are preserved separately as OLD evidence before shared-source application.
Corrected compile/link and native behavior remain separate pending validations;
this source change and the prior failure do not establish Mac or whole-task success.


### Local work-report evidence and native terminal ownership

Extends the FIRST panel/composer, retained history, NativeRecord, immutable skill/input disclosure, protected assistant-result file primitives and existing gated test observer. One local collector projects bounded same-owner retained rows across actual turns; legacy or other-owner history is excluded with coverage. Canonical arguments, purpose and native outcomes remain in the original row. Only missing exact projected replies, original UI first-cause snapshots, immutable identity and turn metadata supplement that row. Optional diagnostic admission yields to original terminal/history promises and cannot fence, retry or change science. Public agent assessments stay unverified. Original terminal capture precedes cleanup; actual pending work is settlement unknown, never invented completion. Early Main sidebar lookup and later relation reveal are distinct original phases.

Manual `/work-report` and immutable native `--assistant-work-reports` share that collector and one frozen writer. Session exposes the option read-only; automatic failure/cancel/retirement capture does not depend on the model. Native receipts correlate exact scope/revision/ID and coverage. A newer busy automatic request has its own missing-export receipt and checked omission counter; there is no pending snapshot queue. Composer acknowledges only that ID's successful terminal receipt under the same VM/text/revisions and no IME/preedit. Native reply preparation and `answer(true)` are prepared/attempted, never proof of provider receipt.

The public schema is `edi.assistant.work-report/1` under reviewed680/683 with committed ffb461d6e version correction: Skill.version is a tagged observed/missing fact. Preserve the actual already verified manifest version at immutable capture, genuinely absent version is not_present and historical unretained version is not_observed; no later disk lookup or invented version. Native identity/input/registration facts may have null row_id when no original history row existed, while capture/scope identity remains bound. No auth/account objects, environment, raw stderr or hidden reasoning enter the source whitelist. Admitted scientific/user strings remain local evidence, not a promise of universal secret detection.

Manual and automatic captures write `reports/work-report.json` beneath the actual saved project's native directory, following `core/src/report_save.cpp`. The capture freezes that directory before asynchronous work; active coalescing and saved-artifact readback require the same destination, including after project replacement or Save As. An unsaved or missing project directory yields the existing bounded storage-unavailable receipt without a chooser, auto-save or app-data fallback. A missing project root is never created; no-work capture still creates no file. The existing native project root must be a directory owned by the current user; ordinary root permissions, including group-writable 0775, are supported. Existing owner-held `reports` directories also retain ordinary native project permissions, including 0755 or 0775; the app does not chmod a shared project folder. Root and reports still require current-user ownership and directory type, no-follow descent and physical namespace identity. A collaborator able to rename directory entries can disrupt publication; such races retain the original refusal/indeterminate/committed-unverified outcomes rather than a verified save. The report file and writer lock remain private. This does not add a report-list entry or change scientific state, Undo or settings.

One fixed project-local namespace, latest report and candidate, reuses original no-follow/identity and atomic no-replace/exchange primitives. Nonblocking mkdir arbitrates writers without stale-PID guessing. A crash leaves a truthful writer-busy/recovery-required state and documented close-all/manual preservation instructions. Before rename failures preserve the prior namespace; after actual rename the writer latches changed before readback, and reports committed_unverified if proof/cleanup fails. Scientific Session Save and its source semantics are untouched. Payload files stay at original record_bytes each and retained_record_bytes combined; no new budget is granted.

Original common retained-output roles include live report reservations and optional metadata. Frozen aliases extend original backing lifetime; encoder/writer/worker/callback/receipt overlap remains reserved. Checked serial allocation cannot wrap. Existing test-observer gates expose read-only actual owner views and fixed once-only writer faults, never actor setters. The original QProcess physical allocation/backing inventory cannot currently be proved, so whole physical aggregate measurement is explicitly unavailable and must not qualify a resource gate; logical queued bytes/reservations are not a measured physical peak. Feature qualification remains held until independent source/gate review and reached checks; this ADR is not runtime or scientific acceptance.


### Held report correction685: failed-transport settlement blocker

This section records a PRIVATE INCOMPLETE successor to held report684, not a
shipped behavior or application authorization. The exact original authoring base
is55777a7606d9df2a24553e239b05c79a81b4c0c5; qualified feature parent, compiler,
tests and runtime remain unknown. Reviewed684 and prior675–677 science remain
literal parents. Root owns future materialization and qualification.

Review837's seven classes require aggregate pre-admission before optional
metadata/receipt/Variant/export construction, real Clear retirement, actual
failure facts before freeze, the original native local-command door, Composer's
pre-callback binding token, exhausted-revision fences before coalescing and stable
fit/save event correlation. Private685 drafts these together and preserves the
early Main/sidebar/reveal/Draft snapshots. Optional diagnostic failure must not
change scientific work, original promises, revocation, Undo, Save or transport
capacity. The e8e233dee10ceba5557d15477f68e3f232316c02 pre-admission fallback
is immediate null-ID report_capacity/pre_admission_capacity, not an artifact,
accepted request or draft-clear acknowledgement. A new unavailable report handle
must remain POD and ordinary VM construction continues.

The failed transport path exposes a concrete missing owning seam. Original
CodexAgent::read retains active_frames_ through fail; fail sets failed_ before
its synchronous failed signal. remainingOutput then refuses that failed live
frame. Original VM generic_fail also retires the process before the corrected
terminal-fact/freeze position; retired_process_ continues that fence. Existing
signals do not announce release of both owners. Reordering capture within the
failure callback cannot prove room; a queued guess, timer, transport relaxation
or new allowance cannot replace proof. Normal failed automatic export is NOT
implemented by this draft. Returning report_capacity honestly does not fulfill
that ordinary failure-report requirement.

The next design must first bind a minimum original transport-owned read-only
settlement notification and bounded once/currentness-bound failure-fact capture.
Original revocation and remainingOutput stay authoritative, cleanup is not
replayed, and unavailable native effects remain unknown. No implementation of
that seam is authorized by this draft. Its exact source trace, remaining
admission/lifetime audit limits and full preposts/inverses are in the private685
blocked handback. Physical aggregate observation remains unavailable; no source
escape is described as reached. This draft is not application/build authority.

###687 complete private report source successor (not applied or qualified)

Authority2106e786b8607a1627685931bc1c07cf9db8c88e elects the complete source
successor to incomplete685, following independent842's source-clear686 design.
The literal685 record above remains a historical draft/blocker, not a statement
that the new source has been shipped or passed. Authoring base is actual557;
feature-qualified parent, compiler, build, tests and runtime remain unbound.

The original history/NativeRecord remains the evidence store. Native submitDraft
and send intercept literal /work-report before provider admission, like Composer.
Successful official Clear retires its report binding at the actual archive commit,
not the later protocol rebind; failed Clear preserves it. Composer binds before
calling capture and checks the same binding/revision/text/IME state on return and
ID-correlated completion. Revision/serial exhaustion precedes reuse. Fit/save
observation IDs survive reply preparation/attempt/completion, and each retained
WorkEvidence points to that exact scientific observation. Attempted transport
answer remains unknown delivery, never delivered. No science operation changes.

Optional metadata/receipt/Variant/build owners are admitted against original
native_room and the shared original Limits before growth. New report handles
remain nonallocating when admission fails. The immutable fixed refusal bank and
cached empty schema template stay charged process-wide after Control death;
Control/receipt leases are declared before owned fields so destruction releases
backing first. Fixed display/active/return/publication/callback/reentry frames and
native failure/process/local shells are admitted before original transport work.
Borrowed source sizing precedes detached fields, schema hashes, UI arrays, skill
and input projections, build strings and deduplication. Ordinary publication
retains its exact original candidate alias when optional supplementation fails;
it never reconstructs arbitrary history or fences an ordinary promise for a
report-capacity error. Metadata ownership transfers callback-free into the original
native retention calculation. Source roles count simultaneous old/new aliases,
not measured physical Qt allocation; physical aggregate remains unavailable.

Official failure still revokes first. Its one bounded native terminal intent
retains actual FailureKind, bounded explanation, original IDs/witnesses and
terminal-retention/pending flags before cleanup. It is neither a report request
nor a writer queue, and has no receipt ID/ACK/document. The already-admitted
immutable lease is passed only to the original transport facade. An observed
private QProcess specialization delegates original DeferredDelete, then uses only
local weak/POD/lease copies after the original delete returns. A matching birth
barrier is published with process_ before start/error callbacks. QObject::destroyed
is not release. Null-lease callers keep the original QProcess path. All five
original frame guards notify after their original inner buffers/counters settle;
read clears reading_ first. Original remainingOutput is byte-for-byte unchanged.
The predicate/hint is a logical precondition, not room or science proof.

The failed terminal slot moves Building→Awaiting only through its own checked
retirement transitions. Either release edge plus the immediate readiness
checkpoint can consume it exactly once. Clear/account/project/reconnect/new
work/deletion cancel it; old/dead/replaced facade notifications cannot populate a
successor. Completing retains the facts-before-freeze fence through callbacks,
including manual reentry. Actual error-row code/explanation and terminal Turn
identity precede the same collector's admission. Pending scientific work and
unretained rows stay unknown. Busy/capacity/exhaustion terminate this one optional
capture; no later room/writer retry, timer, polling or allowance is introduced.
The fixed lease survives detached process and after-delete locals without owning
State. Early Main/sidebar and later reveal/Draft/prefix snapshots are retained
before cleanup; they do not diagnose or repair the owner's unproven Mac cause.

The approved pre-admission-capacity null-ID receipt remains its sole additional
exception: missing/capacity scope/revision/counters, extent_unknown, no artifact,
scope_retired=false, no accepted/coalesced/writer/clear acknowledgement. All
admitted requests use real IDs except original serial exhaustion. Native facts
remain separate from evidence-linked public agent assessment. Publication still
uses the original protected directory/file primitives, one bounded writer and
fixed namespace/interprocess lock; committed-but-unverified is distinct from
precommit preservation. Save/Undo, defaults, Draft continuation and all original
scientific file semantics are unchanged. Source review and reached native/resource
qualification are required before root may apply/build/publish this feature.

###688 callback, Clear and original-writer completion correction

This private source successor preserves literal687 and its failed syntax/source
review evidence. Authorities3b5fa0ba13c8c67c2e3d23361bc754645ec99d1d,
b2e83c23cd94b9e672b431be4e74316ea08953af and
692aa7f8b2acd9a7ed1e17b17983c0d0bed95c77 authorize the finite844 correction and
847-reviewed completion exception. Neither design clear nor these source posts
qualifies compilation, execution or feature publication.

Blocked Building, unfinished Completing and transport Releasing now enter an
explicit helper fence before every active/saved coalescing path. They return a
new real-ID terminal limitation, not the earlier pre-failure artifact. Recursive
entry uses preowned framing without recursively notifying. Ordinary safe exact
snapshot coalescing remains. Failure projection catches only preparation; its
single automatic collector call is outside that catch. Receipt callback throws
are isolated without another collection. Clear records no precommit retirement
or clear_requested first cause. Its original successful archive commit retires
report/failure identity before later callbacks, including disconnected Clear;
a failed commit preserves the original factual Turn, scope and pending failure.
Original cancellation behavior is unchanged.

reserve_disclosure keeps its original qScopeGuard and body: only its dependent
methods move below that deduced-auto definition. The original browser no-op
metadata route remains available. Scope counting accepts borrowed QAnyStringView
and compares views without creating QString backing. Old generated-header macro
failures from the687 diagnostic still require genuine configure; no default or
substitute build fact is introduced.

The fixed-file publication result is latched into one fresh per-writer completion
cell before fallible receipt projection. Its synchronized POD distinguishes
Pending, Queued, Delivering, Settled and Unavailable. Settled means the original
callback executed, never proof an external receiver consumed a signal. The same
cell's immutable bounded fallback receipts retain original ID/scope/revision and
frozen evidence coverage. Known namespace change with unavailable verified
artifact details is committed_unverified/recovery_required=true and artifact
missing/not_observed; uncertain publication is publication_indeterminate with
the same recovery/missing semantics. Only proved unchanged/prepublication failure
is failed_precommit. completion_dispatch_unavailable is a bounded code-owned
error, not copied exception text. Saved requires actual complete artifact facts.

The cell, fallback JSON/Variants, temporary arrays, atomic/shared/observer and
closure payload types are admitted against the same original Limits before
allocation/handoff. A tiny last-worker-capture lease distinguishes a failed launch
with no future writer from a QtConcurrent future whose worker still owns the
attempt. It is not a new process framework, task queue or retry. Worker and
callback lambdas each capture only one plain shared payload. Named payload member
order makes Qt owners die before their role; lambda capture destruction order is
not used as a proof. Cell role is likewise declared before its immutable owners.
Fixed read-only observer views expose the accessible new owners; full physical
aggregate remains unavailable where Qt backing is unobservable.

Worker writes only its cell's atomics and local payload Qt data, and uses the
original Qt dispatch door once. It never inspects or mutates State/Project or
owner-thread Qt state. An early callback claims Pending before enqueue returns;
worker Queued publication cannot overwrite that claim. A failed dispatch can
claim only Pending, so successfully queued ordinary completion remains callback
owned. Original Control tracks this exact cell, never a reset/reused future cell.
Its owner-thread receipt getter/capture checkpoint consumes only proven
Unavailable once, exposes the preowned same-ID limitation and releases only its
own logical busy/active bookkeeping. Actual worker/callback/local leases remain
until their own destruction. A late old callback is inert; old scope completion
cannot overwrite successor display/history or a final receipt.

This narrowly clarifies683's unconditional terminal-signal wording: surviving
receiver plus available original event delivery emits the ordinary single queued
terminal after return. Failed original dispatch or receiver destruction is
unavailable delivery, with no fabricated finished signal/ACK, additional enqueue,
retry, polling, watcher or liveness promise without a surviving event loop/owner
entry. Getter reconciliation emits no signal, launches no work and changes no
scientific/history/Save state. A genuine ordinary saved automatic failure report
is still required; a limitation/capacity receipt is not a positive qualification.
All original remainingOutput/five release guards/limits,675–677/science/Save/Undo,
source whitelist, immutable skills and other687 changes remain exact.


###689 shared app build-identity ownership correction

The FIRST build-identity path generated edi_app_build_commit.cpp separately into
edi_app and edi_app_tests, for the common module's test_observer and the runner's
startup witness. Report688 additionally calls edi::build_commit() from the same
edi_app_module through assistant_view_model. A genuine workflow consumer of the
module therefore exposed the missing executable-owned definition at link time.

The generated source now belongs once to edi_app_module, alongside both module
callers. Its existing edi_app_build_commit custom target is a module dependency;
every real linked consumer inherits generation through that library. The app,
Qt Quick runner and chart benchmark no longer need a separate definition, nor
do normal, immutable-option or Consent module consumers. This is ownership at
the common caller, not a probe shim or consumer-specific symbol. The public
edi/version.hpp declaration and implementation signature remain unchanged.

Both configure-time creation and the every-build custom target retain the same
SOURCE_DIR, output path and MARK_DIRTY=ON invocation of cmake/build_commit.cmake.
Current HEAD and tracked-dirty facts are still read at build time; unchanged
content is not rewritten. Python bindings retain their independent non-dirty
module witness and latency probes retain their distinct MARKER witness. Neither
is moved into edi_core: doing so would change unrelated identity semantics.
SDK executable bootstrap, build options and report688/848 semantics remain exact.

This source correction does not qualify a build or report. Actual failed892
source, generated input and partial kit remain separate retained evidence.
Duplicate-definition, unchanged/changed HEAD, clean/dirty transition and all
module-consumer build closure require independent reached checks on the new
source; old executable success is not current consumer proof.


###691 original-operation control failure classification

FIRST is the existing relation reveal flag and control_unavailable/relation pair,
plus the canonical mapped RecipeRefusal/guidance and admitted outgoing Result
projection. The shared NativeRecord now owns one optional fixed typed cause for
the original operation. NativeWidget, NativeCreateWidget and their actual children
already share that record, so child capture/retention/cleanup cannot erase or
reconstruct it. This replaces the relation-only flag; fresh records start absent,
first cause stays fixed, and final/discarded/retired/replaced owners cannot latch.

Existing explicit workflow/Main/Extra/control/manual-input and actual delivery/
commit confirmation predicates capture closed causes before translated diagnostic
construction or optional logging/report collection. The existing input helper's
Request/stop/completed path carries the optional cause; its per-request fixed
transfer slot preserves it through cleanup, never inferring a cause merely from
false delivery. Unknown exceptions and cleanup-only failures remain unclassified.
No predicates, geometry rules, navigation, input, timing, retries or scientific
setters are replaced. The owner's historical Mac Main cause remains unreproduced.

Only existing action_error/action_field fields cross the original Result
projection. New fixed error literals describe observed workflow/Main/Extra
prerequisites, delivery/commit confirmation and existing manual input. Parameter
and background join the original closed target classes. The original relation
reveal pair stays exact; specific reader/input/type errors retain precedence.
Actual complete/applied/published/adopted/uncertain/prefix facts remain original.
No human message, exception, path, object identity or geometry is projected, and
no diagnostic authorizes a retry, mode switch, bypass or changed scientific value.

The original native maximum admits the longest finite pair's JSON and Qt owners
before work and carries it through outcome, row and escaped response ceilings.
Projection independently admits its key/value owners. POD and Request growth use
the existing sizeof-based record/frame/callback ownership; the synchronous helper
adapter admits its local identity/Request copy before launch. Original inclusive
caps, output charging, fallbacks, once/retirement guards and work-report schemas
remain unchanged. Local nativeOutcome and actual projected_reply keep their
original call/turn/scope ownership and truthful disposition; optional reports are
not needed to produce the provider diagnostic.

Affected tool descriptions and developerInstructions share one fixed declaration
through compile-time literal composition, preserving original catalogue/policy/
consent digest identity and input schemas. Project-assistance registered version,
body marker and content digest move together to1.5.55; its former body1.5.53 marker
was prose, while actual registered index1.5.54 was version authority. Historical
captured versions are not rewritten. Unchanged refinement-strategy remains1.2.17.
Report688/689 build identity ownership and source/science/default/Save/Undo/Draft
contracts remain exact. This private source candidate has no compiler/runtime
qualification; independent whole review and reached origin/partial/once/currentness/
resource/projection checks are required before application or publication.


###692 capture the original helper request before diagnostic translation

FIRST is the original helper's sequence, shared Request and QPointer lifetime
fence around currentness, input and cleanup callbacks. Translation is another
synchronous callback boundary: QTranslator can cancel the original action,
admit a replacement or destroy the helper. fail and stop therefore require the
already captured original Request and sequence from start/advance/cancel. fail
retains its lifetime and original Request before translation, records only that
request's first cause, and calls the expected-original stop only if the helper
survives. stop refuses any replacement before touching its cause, timer or state.
A throwing translator uses the existing original-identity exception/fallback
path; it cannot classify or settle a successor. Unknown reasons stay absent.

The same mandatory identity parameters cover direct successful/failed readback,
manual cancellation and generic fallback calls. Observable final property
readback finishes before the caller's lifetime check and expected-original stop.
The original cleanup, restoration, finishCommit, pointer notification and single
completion order remains unchanged. stop owns a QString header for its original
diagnostic before callbacks, so preowned member fallbacks survive helper deletion
inside completion. No member access follows that completion. The original Request
preparation/retention roles also reserve the bounded guard and QString headers;
no cap, pacing, timer, retry, event path or scientific behavior changes.

The closed cause/literal maps, provider/history/report projection and original
partial receipts retain691 semantics. Registered skill1.5.55 body/index/digest,
report writer and common build-identity ownership remain exact. This correction
is private source only; callback/translator replacement, destruction, throw,
once/retirement and resource escapes still require independent reached checks.


###694 primary native facts survive provider publication

FIRST is native_row's accepted NativeRecord outcome/purpose attachment and
native_reply's direct-refusal primary-row latch. The primary archive/history row
is the sole durable owner in both cases. Direct replies capture the original
row/call/item, thread/turn, FileProjection and transport generation before response
construction or callbacks. All callers now supply explicit original call identity;
there is no default callId that silently omits attachment. Only the matching live
original dynamic call may latch. A missing/mismatched/final/replayed/admitted-
record owner cannot acquire another call's facts. The first retained direct local
outcome remains authoritative; later optional evidence uses that same captured
owner and actual response disposition. This latch runs independently of report
availability or collection. Invalid supplied purpose is not a validated caption;
the actual refusal outcome can still be retained.

Provider public payloads discard the Edi-owned purpose/nativeOutcome fields before
accepted NativeRecord facts are reattached. publish preserves original local facts
on the same primary row and exact dynamic-item identity before capturing
originalNext. Thus either optional preparation or admission fallback keeps those
facts, or publication refuses without replacing the original row. Changed identity
on the same row refuses; Clear may still remove rows. A matching original
NativeRecord may publish its actual stronger settlement, including genuine Undo
facts. Provider completion cannot reconstruct or replace native truth. The wire
projection, public/report row schema and scientific/Undo semantics are unchanged.

Mandatory row detachment and archive writer owners are admitted before mutation;
primary native fact backing is counted independently of optional work metadata in
native_bytes. The prospective primary destination fits before commit, and its
role transfers only after the old local archive alias is released. Original hard
caps, fallback, response delivery/error and at-most-once transport ownership stay
binding. A failed local retention cannot fabricate durability or veto the owed
original response. No second ledger, report history clone, retry actor, navigation
repair, raw-message provider export or new scientific operation exists. Private
source and historical692 qualification are not694 compiler/runtime evidence.


###695 original response conversion precedes capture-only admission

The direct native_reply response role is restored to its original source formula.
It constructs native_response before reserving any capture-specific fixed headers,
row source or backing owners. Projection/encoding/writer/Unicode scratch is dead
when capture admission starts. A capture role that cannot coexist with the actual
returned response is dropped, with its aliases destroyed before their charges;
the same original response still reaches its original once-owned answer path.
Actual response-conversion failure remains outside the capture catch and preserves
its original exception/error behavior. This also applies without report collection.

The pre-conversion FileProjection and exact transport generation remain original.
The successful native_response path performs JSON/encoding and callback-free
capacity operations; retainOutput failure can notify/reenter but then throws out
of conversion. It never continues into row capture on that failure. Capture of the
original row/thread/turn/call follows successful conversion and precedes every
callback-capable primary publication, optional observation and transport answer.
All694 expected-item, first-outcome, reentry, retirement, publication-fallback,
retained-primary and scientific/Undo rules remain. No source alias is retained
without its admitted role, no hard cap increases, and historical syntax/source
review is not actual pressure or runtime proof for695.


###696 original response wire ownership precedes native capture

FIRST is CodexAgent::write's existing required-wire preparation boundary, shared
with request preparation. Native answer uses that same synchronous boundary via
borrowed context/function pointers, with no allocating function wrapper, retained
callback, actor, ledger or wire-schema change. Original response conversion and
wire/line/writer/deferred/future-queue admission happen before native capture.
The deferred path additionally protects its nested flush queue peak while
considering capture; if that extra joint room is absent, only capture is skipped.
Its future reservation transfers callback-free into the existing flush owners.

Both direct native_reply and accepted NativeRecord normal/fallback publication
use this admitted-wire boundary. Reentrant provider canonical updates during the
same finishing NativeCall borrow already-retained primary facts; they do not
publish a new outcome ahead of that wire boundary. Original caller-owned thread/turn/item/RPC scope
remains bound before callbacks, without new owning capture aliases before wire
admission. Capture's fixed/source/temporary/primary-destination roles see actual
wire owners and decline when they cannot coexist. Wire-local declined publication
does not retain another held row. A closed capacity result distinguishes local
room refusal from original storage/identity failure; the former leaves the owed
response and original record facts/Undo intact rather than emitting a native
failure. Original storage/owner failure and original one-attempt answer remain.

Every reserve_disclosure now propagates its already-proved joint VM growth into
the live transport cache before constructing owners. Rollback and release guards
keep their original owner/generation fences; successful updates are callback-free.
Primary backing transfer and optional metadata therefore cannot leave write/read/
flush using an older smaller VM charge. Captured aliases die before role release,
and new permanent primary backing stays counted. This completes conversion,
capture/publication, immediate wire, deferred holding/flush and post-answer
metadata ownership under unchanged hard limits. All695/694/692 first-fact,
projection, partial/once/reentry/retirement/science/Undo contracts remain. Source
reasoning is not reached pressure, compiler, runtime, Mac or CI qualification.


###698 ordinary settlement and bounded incomplete work reports

Prior owners are publish/admit, native_finish/native_owner and the existing
work_snapshot/AssistantWorkReports::capture path. Optional work stamps and
whole-history preparation must not acquire headroom ahead of the mandatory
native primary destination. That destination is admitted against the original
candidate first; both optional preparation and archive-admission fallbacks keep
that same native-fact candidate and its reservation. A genuine mandatory row,
identity or storage failure remains closed.

The admitted-wire callback can decline local capture while still delivering the
original response. An accepted call whose row was skipped or capacity-declined
gets the same row's synchronous settlement opportunity after the original answer
returns and its wire roles release. This is publication of an already-owned
actual outcome, never another native action, response attempt, storage retry or
queued recovery. A storage/identity refusal is not retried. Permanent missing
required history keeps the actual record/reservation/Undo and blocked state,
latches FINISH_HISTORY through the original first-failure owner and presents the
existing retention notice. Successful post-wire settlement does not create a
native failure from a transient capture shortage.

native_owner preserves every original predicate and its short-circuit order.
Its existing code field now distinguishes retired receipts, native retention
blocks, attachment clearing, paused publication, unavailable authentication,
retiring/revoked owners, agent/history interruption, context/history clearing,
questions and input selection/staging. These closed spellings fit the existing
longest Result code and projection sizing; no wire field or allowance grows.
A later refusal is not installed as a new first work cause. No project/focus,
scientific or platform cause is inferred from these owner states.

The report builder keeps its full view when its simultaneous owners fit. When
that construction does not fit, it admits a recent eligible evidence suffix
under the same conservative source/section roles and omits schema bodies with
explicit capacity gaps. It still charges the entire original history backing
when any frozen history slice extends its lifetime. With insufficient room for
that backing, a truthful incomplete document can instead contain build/scope,
known retained/excluded/omitted counts and the original current attempt's known
cause, without retaining a history alias. No-work remains distinct from omitted
work. The earliest retained original workTurn cause is separately deep-detached
only after its complete encoder/parser/JSON construction role fits; it keeps its
original attempt identity. Omitted cause evidence is explicit. The existing
NativeFailure cell has no original turn/row identity, so it is not attached to a
later attempt; its unbound evidence is reported as a gap, while the original cell
and local refusal/notice survive independently of report success.

Receipt, writer, completion/fallback and publication framing is reserved before
the builder chooses evidence. The existing writer still reconciles its exact
final roles, freezes one immutable document and alone publishes/reads back the
artifact. Capacity at a genuine fixed minimum still refuses honestly, with a
closed admission-stage error code in the existing receipt. Manual/automatic,
busy/coalesced/retired/reentry and physical artifact semantics stay unchanged.
Collection disabled/unavailable does not disable primary facts or settlement.
No hard limit, default, actor, ledger, timer, retry queue, schema field, scientific
operation or Undo behavior changes. Source analysis identifies reachable defects;
it does not establish the owner's actual startup cause or a current native pass.


### Bounded native history transfer and exact selected-text preparation

The original primary archive, accepted NativeRecord, direct-reply and provider-item paths share publication admission. An unchanged candidate row explicitly reuses the existing QJsonObject; equality alone does not establish shared backing. Changed rows reserve their complete new native fields while the old archive stays live. Detached array frames remain admitted through candidate/old-array release, and the new primary charge transfers only after queue/archive success. Optional metadata reserves only rows it actually detaches; its failure restores the ordinary candidate and records missing evidence. Required archive encoding keeps its own admitted buffer/writer role even without optional metadata. History size admission uses the existing exact encoded-size traversal before allocating an archive buffer. No history is evicted or compacted and no bound changes.

Selected-file reads keep the original file-id/receipt/hash/whole-source UTF-8 and byte-boundary checks. Because reading is nonmutating, bounded scratch and immutable result ownership are admitted before reading, then the actual validated selected text sizes its original outcome/row/nested-response slots. Scratch dies before that preparation; the result lease survives through owner rechecks and final adoption. The slots still cover encoded and owned success, the prepared refusal, retirement and closed projected response framing. No raw-byte length is substituted for escaped JSON size and the legal read limit remains unchanged. Bounded literal-only admission-stage diagnostics distinguish primary/encoder/read failures without source text, credentials or exception strings. Measurement guidance favors needed header/source ranges plus native full-data loading and inspection; full legal source reads remain available.


### Released-owner terminal reconciliation and completed refresh reservations

Official failure first preserves the callback-entry cause, scope/attempt/thread/turn and native-pending facts in its original admitted completion frame. A failed live output owner still refuses new growth. If that prevents mandatory interruption of pending history, the existing output-owner release notification reconciles it only after Released and exact original owner/generation checks, before final diagnostic/turn facts and report freeze. The same mandatory settlement applies when automatic export and manual collection are off; export remains optional. Detached pending-row/array construction and the original archive encoder stay admitted. Missing release observation or a refused reconciliation is explicit, never relabeled retained. No provider/native action/answer is replayed and no late manual metadata is invented.

An accepted call retains its original future post-write context slot through mutation, intermediate refreshes, final response construction and its final refresh. Only after that final refresh stack unwinds under the same record/receipt/RPC/transport may the original call mark the refresh phase settled and release that future reservation. Actual refreshed context/stamp/receipt and all result/wire/archive owners remain counted. Copies held by widgets, Save or late callbacks never write phase state back; an unexpected refresh after settlement refuses before context allocation. A new call starts with its own pending reservation. Codec diagnostics record requested bytes and the original admission query's available bytes when known; no budget query runs in a catch, and no cap changes. Fine-grained stage diagnostics remain terminal-only.


### Actual payload limits replace predictive capacity reservations

The owner explicitly removed predictive memory reservations on 2026-10-23. This
supersedes the earlier aggregate VM/report ownership-accounting and future-role
admission requirements in this ADR. The previous native_bytes/native_room ledger,
reserve_disclosure guards, synthetic maximum native-result templates and their
coupling to CodexAgent retained-output capacity are removed. They could turn a
valid native action into a transport disconnect before its actual result existed.
No replacement quota planner, fictional available-room return or no-op reservation
helper is introduced.

Native calls retain their actual original/canonical inputs, current project and
file identity, RPC/thread/turn correlation, once response and truthful pending or
unconfirmed outcome. The actual constructed result and response keep their
existing encoded payload ceilings. Actual persisted history keeps its existing
encoded-size and row-count bounds; future maximum terminal rows are no longer
added to that size. Lease/TerminalRetention remains lifecycle/response ownership,
not a promise of hypothetical memory. An allocation or storage failure after an
applied action preserves its factual fallback and does not replay or roll back the
native operation.

The transport bounds actual protocol records, input chunks, cumulative wire bytes,
requests, pending requests and queued/deferred writes using the existing limits.
It does not include scientific-action promises, report snapshots or a VM-wide
physical-memory estimate. Process birth/generation, active call frames, deferred
process deletion and Released-qualified original failure reconciliation remain.
Their lifetime observation is independent of memory quotas.

The local work-report writer has no global report-byte ledger or predicted
construction/codec/worker reservations. Its existing Control supplies lifecycle
ownership directly; it does not own its worker or transport, so that lifetime
reference introduces no cycle. The existing single-writer, immutable snapshot,
receipt/completion correlation and project-bound coalescing remain. Reports are
selected and checked against the actual encoded artifact ceiling. Optional
metadata or export allocation failures produce explicit incomplete/unavailable
report evidence and cannot consume a scientific-action quota.

Argument/privacy validation, approved input scope, selected-file size/range/UTF-8
and whole-file identity checks, actual context/catalog/input limits, original
control authorization, ordinary Undo, project/file ownership, no-follow directory
and file checks, private report/lock permissions and atomic publication/readback
protections are retained. Operation-local SDK source/calculation bounds remain
ordinary bounds of those APIs; they are not subtracted from a shared future-memory
budget. The owner override does not change numerical/scientific defaults or raise
a declared protocol, file, history or artifact limit.


### Authoritative read tools share the inspection settlement path

The original inspect_project path also governs list_parameters and diagnostics.
All three read the complete current native context under the same original
project/account/thread/input disclosure and current policy. Before projecting
the tool's existing reply fields, the host checks that complete context against
the approved disclosure and rechecks its captured scientific stamps. Each read
keeps its original call/response and actual payload/history limits.

This matters after ordinary Save: adopting rounded saved values can start an
asynchronous preview whose later publication completes dependent values. An
older scientific receipt must then remain stale. A requested authoritative read
can observe the current state through the existing inspection path; it is not
rejected merely because that earlier scientific snapshot changed. Only a
successful, durably retained, same-owner read may publish its separate fresh
inspection receipt. Old receipts are retired through the original settlement
logic, so late editors/callbacks cannot reuse them.

Mutation tools, read_selected_file and acquire_inputs keep their existing
native_current requirement. No stale stamp is accepted for a write, no project
value is modified by inspection, no Save/calculation is replayed, and no new
asynchronous Save hook or implicit file authority is introduced. The returned
parameter/diagnostic projection remains unchanged; its receipt proof uses the
complete context rather than that projection.


## Current-owner continuity, recovery and developer provisioning (2026-10-27)

Prior art is the original Session static QML factory, native scalar-control receipts/Undo,
selected-file controller collection, CodexAgent operation clock, WorkReport snapshot/writer,
DiagnosticsDialog and the official runtime staging verifier. These owners remain authoritative.

- Session requires an explicit QObject parent at C++ construction, as in the first assistant.
  It is intentionally not default constructible: Qt must select static create(engine, scriptEngine)
  and receive configure_engine's prepared, engine-parented, CppOwnership Session. A second implicit
  QML Session is not the current-session action owner.
- Ordinary empty-to-created setup retains the genuine task and admitted bytes. The replacement
  controller receives a fresh actual selected collection; preowned immutable input-origin wrappers
  bind that new collection/generation to duplicated original descriptors and physical identities.
  Ordinary Create keeps its original preparation exception in the local outcome error; visible
  refusal cannot replace an earlier factual preparation cause with a generic confirmation message.
  Both prepared controller handoffs use the same complete context enrichment as ordinary outgoing
  context, including their actual captured skill declarations/source fingerprint before disclosure
  validation. A native-only partial envelope never bypasses the skill proof.
  Old captures retain their old identity. Unrelated project/account/Clear boundaries still retire it.
- Fit reaches the current statusBar.fit.button and original FitViewModel on any ordinary enabled
  page; it does not require an obsolete Analysis tab. The persistent cue uses the Save highlight
  theme colour. Current native scalar actions also expose SC extinction_type and mosaic_distribution
  through the original ExperimentViewModel setters, offered choices and prepared applied/published
  receipt. The original family Undo owns every optional extinction parameter, detached handle,
  relation, free flag and fit metadata. Numeric crystal_radius/domain_radius/mosaic_spread remain
  normal parameter paths; no example-specific operation, start or engine workaround is introduced.
- Assistant work has zero total/idle deadline until actual completion, explicit Stop or owner
  retirement. Active native/human waits work with zero budgets. Bounded individual connection,
  authentication, protocol and network operations retain their existing limits.
- Local server-request retention exceptions retain account and task authority when the original
  channel survives. Return the same call's truthful partial/refused outcome and bounded app-owned
  diagnostic; automatically retain first_stage/first_class in the existing projected workEvidence
  without replacing unrelated evidence. A missing row/capacity gap remains explicit.
  Do not reinterpret every allocation,
  unsupported native call or read refusal as expired authentication.
- Initial official threads are durable (ephemeral=false). A recoverable transport failure can retain
  the original opaque thread ID only with the same actual project/model, generation, approved
  inputs/skills/disclosure and staging workspace. Reconnect verifies the actual managed account,
  then uses thread/resume(threadId, excludeTurns=true), preserving the once ledger and own visible
  conversation without importing a second history. No uncertain scientific call is replayed.
  The same borrowed input identity covers powder and SC presence/sample form, integer h/k/l and
  double measured intensity/sigma/per-reflection wavelength, with exact per-column written stamps
  and typed byte widths. Equal-value writes recompute the same semantic digest; changed same-shape
  observations cannot reuse old disclosure or recovery authority. Calculated columns are excluded.
  Explicit Clear/sign-out/account change/unrelated project retires resume authority. A failed or
  unsupported resume is not presented as a successful new instance of the old thread.
- The existing bounded report snapshot supplies one in-memory current/last JSON document from
  work start, including before a project exists and after helper reconnect. Preferences > AI opens
  the existing DiagnosticsDialog with this complete selectable document and Copy; there is no
  duplicate header button or automatic report chatter. Existing project reports/work-report.json
  remains the ordinary settled/final mirror. A capture gap preserves the last useful document and
  records missing evidence, never a fabricated scientific outcome. Opening a fresh retired scope
  without an actual attempt preserves the original last document and its original scope/attempt;
  genuine new work captures current evidence even before any provider row exists. Regression attempts retain
  their own exported artifacts; ordinary ZIP working-root/save-pack ownership is unchanged.

Pixi's assistant-runtime task is the sole developer version/checksum source. Its developer-only
Python provisioner verifies the official native archive, exact regular/executable layout and an
immutable content-addressed input before atomically publishing input.json. --offline reuses the
same canonical archive and refuses missing/corrupt inputs. CMake performs no runtime download or
independent version election: it verifies that manifest/member closure, then reuses the existing
staging/legal/publication/build/install verifier. Generated version metadata comes from the input.
Installed users receive native binaries/resources via the existing bundle/install route, without
Python, Node or Pixi. Platform installers and complete LGPL source delivery remain unqualified.

The stock supported shell_tool/view_image/stable_environment_tools/apps/plugins/remote_plugin/
multi_agent switches and empty runtime environments disable those routes; hosted public search
remains enabled and exact configured skill bodies are supplied directly as instructions. These
switches do not prove a universal exclusion of arbitrary externally configured MCP servers in the
stock public JSONL API. No eager MCP discovery, global profile mutation,
guessed allowlist flag or custom Rust runtime is used to claim that unresolved boundary closed.
`CODEX_HOME` is set only for an added account (ADR-0108 section 8).
Actual advertisement/dispatch, same-thread resume, OFF/ON native behavior and model/scientific
regressions require independent execution; this source decision alone certifies none of them.


Direct refusal projection has one code owner: Result's existing closed status/code mapping.
The fixed-field walker must not independently add code before that mapping: its borrowed size
pass would count two JSON members while QJsonObject materialization overwrites one. Both normal
and fallback/native refusals use this same exact byte/materialized-wire contract; Diagnostic's
independent code field remains ordinary data. Project-required refusal records its actual stage,
and local retention refusal uses the already declared retention_blocked code, without changing
validation/admission ordering or replaying any action.

## 2026-10-27: ordinary metadata, continuous work and recoverable diagnostics

Owner decision 85655dc41 supersedes the earlier cumulative work/history capacity policies in this
ADR. The FIRST owners remain the ordinary ProjectDescriptionDialog/Create defaults, Session,
ExperimentViewModel type editor, public history archive, typed event decoder and report projection.

Native create_project offers optional name, title and description. Delegated setup supplies useful
metadata from the actual objective; omission retains normal preferences/defaults. Before OFF/ON
paths diverge, the original name field's actual validator checks the literal requested basename:
2–31 ASCII characters, letter first, then letters/digits/underscore/dash/dot. Invalid explicit
names refuse before any write with target createProject.name and PROJECT_NAME_VALIDATION; they
are never silently renamed. This adapter rule does not narrow the core filesystem/rename APIs.
ON enters all three original fields and presses the ordinary OK; OFF supplies the same metadata
to Session. Success returns actual current name/title/description/path and saved facts. Those
informational Result fields have one projection owner and matching borrowed-byte/wire counts.

The ordinary set_experiment_type action also exposes sampleForm using actual offered native
choices. Its existing no-measured-data restriction, factory resets, replacement experiment ID,
currentness and Undo remain authoritative. A caller follows datasets[0].id after a type change;
single crystal is an ordinary sample-form token, not a new scientific setup recipe.

Valid work has no artificial cumulative stream-byte/event/item/call/history/context/output quota
that aborts science or disconnects the account. Typed JSON/Unicode/nesting, IDs, actual arithmetic
overflow, authorization, selected-file/skill boundaries, scientific validity and original-owner
checks remain. Individual connection/authentication/protocol deadlines remain separate from an
unlimited task. Transport drains fixed-size chunks and uses existing write backpressure; complete
actual records are measured rather than pre-reserving a hypothetical maximum future response.
History is written through the existing atomic QSaveFile archive one row at a time. Failed local
history/report publication records an evidence gap and retains actual rows; maintenance never
requires Clear before valid science. Bounded optional report snapshots disclose omitted evidence.
No larger arbitrary quota, new shadow history store or invented protocol allowance replaces the
removed work gates.

Connection and disclosure are separate from uncertain-mutation reconciliation. Local retention
flags do not disable Connect or same-identity thread/resume; a successful connection preserves
existing once receipts and does not replay uncertain edits. Scientific mutations remain fenced
until an actually delivered inspect_project receipt reconciles unchanged authoritative state.
Explicit Clear, sign-out, account change and unrelated project boundaries still retire authority.

Typed EVENT failures persist fixed method/first_stage/first_class facts as observed values in the
existing workEvidence.event_failure, including an error row when no native call exists. First
local-request and event causes survive later evidence refresh, final capture and reconnect. No raw
provider payload, secret or arbitrary exception text is copied. A local allocation/capacity failure
in observation is not authentication revocation; genuine invalid protocol can retire its channel
while preserving lawful same-project recovery. The owner's screenshot's exact trigger is not
inferred from this correction. Source, native runtime, live science, CI and release qualification
remain separate; this decision does not certify any pending gate or platform.


### 2026-10-28: complete action admission and original deferred form outcomes

The no-work-quota decision includes the live relation declaration/schema/preparation, optional
compound row/description parser and shared FormText/Choose paths. Required shape/minimum rows,
actual IDs/Unicode/overflow, scientific validation and original field acceptance remain distinct;
selected-file/skill/consent/protocol boundaries are not removed by a blanket Limits search.

Original Title is a single-line TextInput whose pinned Qt6.11.2 default maximumLength is32767
UTF-16 units (qquicktextinput_p_p.h). The adapter describes that actual field and checks its live
maximumLength and control-character acceptance before OFF/ON diverge. It never raises the manual
limit or truncates supplied metadata. Multiline Description has no extra assistant work-byte quota.

An EVENT failure before a user work attempt is retained in the existing canonical history under
its actual current scope, with work attempt/turn identity explicitly not observed. It creates no
user query or new once ledger. Current diagnostics can be materialized transiently for Preferences
while the last useful attempt document remains cached unchanged; later genuine work and the
ordinary project mirror include the original scoped row. Scope/account retirement cannot relabel
older project evidence or copy old terminal metadata onto the new error. The last-cache guard stays.

The FIRST AppState.afterChanges and normal dialog acceptance deliberately use Qt.callLater.
Normal and compound Create therefore retain the original form/token and observe its actual
opened/accepted/rejected outcomes. A real accepted physical confirmation owns one preprepared
receipt for the later ordinary Session call; mouse-return is not proof of opening/adoption, and
injecting() is not required after that original mouse stack has unwound. Existing Session facts
settle the original Create or advance its compound continuation. No alternate Create button,
generic click framework, guessed timer-success test, busy bypass or scientific replay is added.
Stop/manual takeover and exact owner/currentness still retire only their original obligation.

Fresh optional compound Create uses the same live original Name validation before OFF/ON split,
with the same exact field/stage refusal and a second original-field check at visible confirmation
preparation. Equal programmatically assigned text is not an acceptableInput receipt. Its schema
describes the fresh-name rule; completing an existing owned partial project keeps that project's
actual name/metadata and never applies a new-project validator to rename it. Global core/rename
rules stay broader and unchanged.


### 2026-10-28: original multiline editor and complete background projection

The original ProjectDescriptionDialog Description is a MultiLineField ScrollView containing an
existing TextArea. Its native control name belongs to that actual editor through editorObjectName,
not to the scrolling wrapper. Normal and optional compound Create reuse that one target and the
shared genuine click, active-focus, IME, multiline and exact-owner checks. The original field's
text alias and dialog acceptance still own metadata and Create; no focus forcing, new widget or
alternate input/action path is introduced. As a multiline TextArea grows beyond its original
ScrollView, the pointer point uses the actual editor/viewport clip intersection. The existing
final ancestor visibility checks remain, so long accepted text cannot turn its genuine focused
editor into a false off-screen target. Neither field size nor scroll/focus state is assigned.

The closed outgoing Background role carries the core's actual terms and estimate metadata as
well as anchors. BackgroundTerm and BackgroundEstimate reuse the same typed measuring and
materialization walk for approved thread context and inspect_project results. Only actual core
fields and null/value semantics are projected; unknown fields remain excluded. This closes the
gap where core context was current but the model-visible projection omitted native ownership
mode, saved estimate settings or polynomial/Chebyshev coefficients.

Genuinely omitted mapped atom Wyckoff declarations use Crysta's existing wyckoff_position_of
matcher, the owner used by native CIF import. Its CIF site tolerance is 0.01 Angstrom divided
by completed cell lengths (Crysta src/core/cif_import.cpp, kWyckoffTolerance and tolerance setup;
ADR-0103). This is a native import convention, not a specimen-specific fitted value. Explicit
declarations remain unchanged. Only the inferred letter is supplied; existing native completion
and mapped exact-coordinate/occupancy/ADP checks still reject a requested literal the native
constraints would change. Show actions applies the resolved declaration through the original
atom-row method, with no mandatory manual Wyckoff entry, extra parser or independent matcher.
The ordinary native first-atom factory and CIF importer retain their original behavior.


### 2026-10-28: reveal a current control before requiring its clipped point

Estimate and background naming first discover the unique original Background
control under the current experiment's Main group. This shares the existing
background-row owner lookup, independently of whether a viewport currently clips
the control. The normal reveal helper opens its original group and scrolls its
original ScrollView through genuine input before the final target checks/cue.
Bounded controls and group headers use their full vertical bounds to discover
clipping; virtualized tables and multiline editors retain their row/clip owners.

The actual manual Estimate failure was an enabled current button below the
viewport. Automatic mode's disabled manual Estimate control stays disabled and
refuses without a mode/algorithm change. Both modes retain the same native
Estimate operation/settings, recorded outcome and Undo; only visible presentation
requires this existing reveal path. No unchecked click, forced scroll/focus,
extra delay, parser, new scientific policy or substituted control is added.

### 2026-10-28: Estimate retains its originally requested experiment

The first ordinary Estimate owner remains ProjectViewModel::estimateBackgroundOutcome.
Its public signature and manual UI behavior stay intact; the private shared effect
accepts an optional original member and refuses a different selected member before
estimation or Undo allocation. The assistant records the admitted canonical ID,
ExperimentViewModel and native member before following a page, in both presentation
modes. Discovery, reveal, cue preparation/completion and the effect recheck that
original selected owner, including a reused Background control. Existing background
naming/edit paths retain their pinned member and ordinary consumed-input receipts.

A selection change before the write is a no-effect refusal. A change during effect
publication or context refresh preserves actual applied/Undo facts and reports
incomplete presentation. The same private effect is used for the optional compound
setup's captured native member. Model WorkStamps are still required but do not stand
in for UI selection; no forced selection, AUTO enablement or scientific algorithm
change is introduced.

### 2026-10-28: separate compound writes retain the original operation

Completing an existing empty project and adopting a fresh compound project both
publish ordinary callbacks before the optional default Estimate. The real candidate
member is captured through ItemVec's indexed API only after checking that the
collection is nonempty; a missing required member refuses before adoption.

After population/adoption returns, the next Estimate requires the original live
creation/call/receipt, actual Session/project target and uncanceled operation. Its
post-adoption ownership check does not compare stale pre-population WorkStamps.
Stop or a successor revokes this next separate write even when the original member
still exists. Refresh also requires the original continuation; visible setup checks
its existing owner immediately before the same effect and after publication.
Actual population/adoption and Estimate/Undo prefixes remain partial facts when
interrupted, without rollback, replay, or answering/releasing a successor's owners.

### 2026-10-28: tool addresses and native parameter identities are distinct

The first parameter walker supplies parameters[].path to context, parameter tools,
GUI registry and alias-target decoding. Its separate unique_name is the native
relation identity. Tool path fields and the project-assistance skill explain this
difference and require copying the actual offered path, including the native
single/multiple-owner grammar. No accepted address, prefix alias or name rewrite
is added; decoder identity, dependence and scientific validation stay unchanged.

Before native admission, recognized core Refusal values from parameter/relation
preparation retain the first Controller failure owner's sanitized message. The
existing closed native result code maps its broad category, while existing
diagnostics retain the exact core code/message and target identifies parameter
or relation. Other exception types keep their existing safe generic handling; no
arbitrary exception payload is published or new error mechanism introduced.

### 2026-10-28: original workflow readiness precedes visible navigation

The first WorkflowTabButton owns its real asynchronous Loader/preparing state;
WorkflowPage owns current/enabled and its actual Session project. A preparing
workflow tab is discovered before final input usability. The same native frame
waits only for its original Loader status/enabled notifications, coalesced on the
GUI event loop, then resumes its ordinary tab click. It adds no clock deadline,
polling, tool replay, forced enablement or programmatic tab selection. Loader
error or a genuinely disabled project capability refuses with a factual bounded
message. Stop, owner loss and frame cleanup retire the original notification wait.

Checked alone is not page ownership. Shared parameter/background/relation and
compound/individual routes confirm the original tab's real loaded item is current,
enabled and bound to the same project before named-control discovery or visible
effects. File cues retain that proof through completion. Ordinary OFF native model
effects and the page-independent status-bar Fit retain their existing contracts.
Individual progress keeps its already bounded refusal message rather than dropping
it when selecting the typed individual result. No input parser, scientific rule,
appearance or pinned dependency changes.

Recognized unsupported-model preparation uses status=unavailable alongside the
existing unavailable category, so the sole closed outgoing code owner preserves
that category. Invalid arguments, scope refusal and resource exhaustion retain
their existing category paths; exact core diagnostics remain separate facts.


## 2026-10-28: native fit origin and attempted control evidence

The FIRST fit owner is `FitViewModel::ended`/`scanEnded`, its native completion and
`automaticResultsRequested`; the normal results window and explicit status-bar results action
remain original controls. `finished` and `scanFinished` announce a result regardless of origin.
Main therefore consumes the existing origin-specific automatic-presentation request, with the
existing `showFitResults` preference, instead of opening a popup on the universal completion
signals. Native assistant fits retain their actual result without unsolicited results presentation;
manual fits/scans and explicit status-results opening retain their ordinary behavior. The results
window is a popup; its actual modal property is observed rather than assumed.

The FIRST local diagnostic owners are `workUI`, `work_latch_ui`, `work_merge`,
`work_call_evidence` and the automatic snapshot exporter. Previously only Main-sidebar and
relation target-reveal paths latched UI events; Extra navigation and individual native Load
attempts could settle without attempted-control evidence. The existing shared `control_start`
now adds call-scoped attempt and helper-completion facts to that same row, while the deferred
Extra post-check is distinct from pointer delivery. Individual refusal records the original
declared target even when no live target was retained. Helper delivery means actual input
submission, not a claim that the requested control fired or a scientific edit committed.

Fixed local facts include the actual control identifier, checked state, scene bounds, current
page and owner match, original helper usability, focus type/known popup owner, and actual
visibility/modal/content bounds of the known results popups. They contain no editor text,
scientific input dump, credential, arbitrary QObject traversal dump or inferred hit-test result.
Missing, ambiguous or deleted targets remain explicitly unknown. Current call/receipt/RPC,
original row and report scope must still match; no successor row acquires an old event.

This remains optional observation in the existing report owner. Capture/callback-copy/storage
failures mark an evidence gap and preserve the original completion/action path, with no new
work quota, logger, input permission, retry, timer or scientific admission condition. Existing
exporter logic derives UI event IDs and `observations.ui` from the same retained row events.


## 2026-10-28: common required purpose and native optional Title

The FIRST required-purpose owner remains `assistant_native_purpose`, before native admission.
Its strict nonempty string/control-character rules remain identical for all registered actions.
The argument-stage refusal channel reuses that pure validator to identify this common missing
or malformed field, returning closed `invalid_arguments`/`unsupported_input`/`purpose` facts
and fixed actionable text. It does not dump arbitrary exception messages, infer successful
admission, relax a schema, add aliases or reinterpret the failure as capacity/scientific invalidity.

The FIRST ordinary Create owner is `Session::createProjectImpl`: an empty Title retains the
actual native `ProjectMetadata` default. Both the original empty form and native omission may
therefore produce a different stored Title from the empty input spelling. The adapter's
pre-adoption metadata identity check compares against that same native default while retaining
the exact original form/input text, owner/name/description/location checks and actual created
receipt. Explicit nonempty Titles still match exactly; no default string is hardcoded, no user
value is silently renamed and no global model/Session/manual behavior changes.

An unsaved existing project continues through the original Session Save As intent, original
format choice and native destination chooser. A waiting format/destination is pending, not a
project save, a GUI stall or a missing tool response. No automatic Folder selection, chooser
acceptance, saved=true fabrication or alternate writer is introduced by these corrections.


## 2026-10-28: canonical history durability off the GUI and delegated Save As

The FIRST canonical owner is State::publish/work_merge, its app-local JSON array,
initial read/recovery, legacy controller send and both explicit Clear entrances. The
FIRST background owner is background.hpp/run_in_background and the immutable report
writer/completion lifetime. AssistantHistoryArchive is a small app-only file owner
using that same background mechanism, not another provider, logger or work policy.
It retains the existing array format, atomic QSaveFile replacement and private owner
permissions. Read/parse, row encoding, directory creation, writes and commit happen
in the background; the GUI retains canonical rows and native receipts immediately.

One archive target has one ordered active commit and the newest complete pending
snapshot. Intermediate versions may coalesce only because the later full canonical
array retains their rows, actual native effects and supplements, except an explicit
logical Clear's authorized removal. The shared file owner/revisions survive receiver
replacement/destruction and drain accepted latest work without accessing State, a
ProjectVM or transport. A replacement VM starts with accepted immutable memory rather
than a stale on-disk file. Failures retain the canonical memory/latest snapshot and
fixed stage/revision; they never expire sign-in, replay native work or veto science.
No GUI join, polling loop, new task quota or deadline is introduced. Threaded desktop
builds use the existing QtConcurrent path; the existing single-owner WebAssembly
mode is not claimed as proof of off-GUI filesystem execution.

Initial read/parse is asynchronous. Before it completes, current rows form a retained
provisional tail; the loaded historical prefix is prepended without rewriting row
identities/scopes or replacing newer rows. An intervening logical Clear suppresses
that prefix. Unreadable originals remain untouched and the worker freezes its actual
new recovered pathname before later snapshots write. Project/account/reconnect scope
changes do not rebind archive jobs or turn history durability into resume authority.

Clear's existing immediate memory/consent/once retirement is a logical discard, not
a disk acknowledgment. Both doors mark its archive revision. Only an actual committed
revision at or beyond that barrier can make it durable; a later full post-Clear
snapshot can satisfy it while preserving new rows. Older snapshots cannot become
the final file afterward. Pending/failed/durable revisions and fixed failure stage
are separate from primary interaction error, so ordinary error.clear cannot hide a
storage failure. Metadata callbacks never republish canonical history acknowledgments
into another write. Explicit current/last diagnostics include this local persistence
state without relabeling old native/project rows.

The related report-artifact cache no longer hashes files synchronously during GUI
capture. Its original frozen background writer verifies a same-scope/revision/root
artifact before reuse, or performs the original verified atomic publication. Existing
file identity/hash and retired/current receipt guards remain authoritative.

The FIRST fresh Save owner is NativeSave, Session's exact AssistantSaveChoice intent,
the original Main saveAs.choice format/OK and Session::suggestedSaveTarget/
assistantSaveAsTarget/saveProjectAs. The task already delegates routine creation and
saving: a native intent now completes this ordinary selected/default Folder/ZIP/copy
choice and suggested destination instead of waiting for repeated human acceptance.
It does not set Folder irrespective of the original form, infer a different basename,
create a custom picker or grant arbitrary helper filesystem access. OFF invokes the
same ordinary acceptance owner; ON operates its genuine original OK after its actual
opened notification. Manual Save As still follows the original destination picker.

Current Session/project/epoch/receipt/token, the actual original form/control and once
consumption remain checked through readiness and acceptance. A known existing file,
folder or symlink is refused before write rather than silently overwritten; an explicit
basename stays literal. Cancellation/owner loss cleans only the original intent/dialog.
Actual ordinary commit controls saved, the actual destination is returned as path, and
a copy does not claim the current project moved. No queued/suggested path is a save,
no helper reply substitutes for commit, and no new provider resume/chooser API exists.
Native schemas, compiled instructions and the bundled skill describe the same route.


## 2026-10-28: failure-atomic history activation and published UI messages

The shared canonical archive handle is provisional while State/AVM bind and its
original Session initialize. Initial background reads may proceed, but a candidate
can neither revoke the previous lease nor queue its own canonical replacement.
Session commits the receiver/token only at the end of its actual initialization;
standalone AVMs commit after their own bind. An abandoned candidate therefore leaves
the surviving owner's token, notices and already accepted ordered snapshots intact.
Activation prepares before its callback-free token transfer. Latest accepted rows
are carried forward and genuinely new candidate rows appended without resurrecting
old rows removed by Clear. Committed retired predecessors cannot reclaim a new token.
Accepted writes still drain without the GUI receiver, and local failures remain
non-durable/non-veto facts through the same persistence metadata owner.

Automatic local report observations additionally snapshot the original current
Session.loadWarnings published table, including actual text/severity and its existing
public key ordering. They identify the exact current scope and are explicitly a UI
publication list, potentially historical within that project, not a new current-error
classification. They do not clear/recolor warnings or enter default provider context.
Missing/current-owner failures stay explicit and do not veto scientific work.


## 2026-10-28: complete local work-report snapshots

The first local report producer is State::work_snapshot, its last-useful cache,
and AssistantWorkReports' existing immutable background file writer. The prior
1 MiB record quota could omit otherwise retained rows, strip skill/schema bodies,
then prevent a later snapshot while the Preferences reader silently returned an
older useful document. Local reports now retain all eligible evidence and bodies
without aggregate admission quotas or the separate provider JSON-depth walk.
Actual Qt encoding/allocation, filesystem ownership and atomic publication may
still fail factually; identity, exact byte count and streamed hash verification
remain authoritative. No provider payload policy, source scope or scientific
admission changes. The original worker still owns its immutable accepted write.

Preferences annotates a returned copy with current-versus-last-useful freshness
and the fixed cause/scope/revision of a failed capture. It does not relabel the
original report's project/account/scope, overwrite useful history on failure,
create a second log, or turn diagnostic failure into a scientific veto. A failed
cache attempt does not itself advance history/report revision indefinitely.


## 2026-10-28: fresh native save namespace

The first folder serializer remains save_project_via_crysta and the elected
unchanged native SDK writer; the first ZIP encoder remains write_project_archive.
A precheck of only the requested final path did not protect the writers'
predictable staging/previous sidecars or a concurrently created final entry.
Fresh Create/Save As/Folder/ZIP/copy now execute the existing native staged save,
readback/adoption and scan preparation inside an exclusive recorded sibling root.
The same ZIP encoder has a private fresh publication route. One existing atomic
no-replace primitive publishes the requested final child; no destination is
reserved and no sidecar outside the owned root is overwritten. Existing owned
current/manual overwrite routes remain ordinary native operations.

Folder publication prepares native project/metadata paths and the original scan
listing's immutable source before moving the staged folder. Nested or alias
sources use the actual physical native seed spelling, so unchanged SDK output
exclusions remain effective; only the known empty copied scratch directory is
removed. Recorded cleanup resolves its nearest actual owned root, not an older
live ancestor. The existing Session pending-source/origin lifetime pin spans
ZIP commit/adoption/final bookkeeping. Actual partial commits and successor
ownership remain factual; no rollback, repeated write, second serializer, SDK
patch, general reservation manager or whole-Open policy change is introduced.


## 2026-10-28: the original Free-column popup owns its choice

The first group action remains the current ParametersGroup Free header and its
FreeHeaderMenu.apply, with the existing exact-member prepared receipt and ordinary
Undo. Opening it retains the original header/menu/filter. Choice lookup is scoped
to that same visible popup's actual content, not a re-discovered background
workflow viewport. Original project/window/call/filter/eligible membership and
choice ownership are checked through the visual cue and after preparation before
the existing once action. An unavailable/changed header, menu, filter, membership
or choice reports its actual bounded cause; no forced open, new input, style,
geometry change or fallback after uncertainty is introduced.

Corrected manual evidence proved this original menu works when the normal sidebar
is exposed. This repairs a source owner mismatch; the retained live failure did
not capture enough popup state to assign an exclusive cause. The later isolated
native discriminator stopped at an earlier sidebar prerequisite and did not reach
the popup boundary. Neither run justifies changing the manual header itself.


### Analysis filter admission and diagnostic retention

The original Analysis table/filter belongs to its current project's ParametersGroup.
Reading that model does not require an already exposed table hit point. Discover
the exact original Basic sidebar controls first, retain their actual model owner,
then use original group/scroll reveal before a needed reset or category choice.
A reveal resumes the same pending filter stage rather than skipping to a row
under stale filters. Equal category needs no selector input. Actual row, model,
missing/ambiguous control and category predicates report fixed factual phases
through the existing call-scoped workUI/result owners. No speculative timeout or
model-readiness retry is introduced.

Local workUI events are retained without the old stream-event count drop; actual
allocation/encoding failures still report missed evidence and never veto science.
Provider protocol/currentness/identity guards are separate and unchanged.


### Reveal completion follows the original target, not a mandatory scroll delta

A normal group/table layout change can expose the original control while an
already-admitted genuine wheel action leaves contentY unchanged. Its existing
completion now rechecks the surviving original wanted/control/row scope, full
viewport/window/clipping bounds and ordinary usability; if reachable it resumes
the same original route, which rechecks the exact current member before writing.
Unchanged scrolling with an unreachable target still refuses and retains the
original full target-reveal/viewport facts. No scroll/group/index assignment,
extra input, timing/budget increase or scientific fallback is introduced. The
old live refusal's exclusive cause remains unproved; this closes the identified
postcondition class rather than changing the original manual UI.

The existing Create/setup instruction also requires awaiting an actual prerequisite
outcome before dependent calls and reconciling refusal/adoption. Literal names
and existing-destination no-clobber remain unchanged; a lawful subsequent request
is distinct from silently renaming or overwriting the original request.


### User-oriented activity labels without changing the original record

The FIRST optional-purpose helper owns translatable intent labels for every
advertised native action and the retained legacy operation, with a generic
nontechnical fallback. Genuine supplied purpose text stays literal and optional;
original arguments/tool IDs, outcome classification and purpose-source provenance
remain in the payload/report. A thin read-only QML presentation bridge reuses
that helper instead of maintaining a second partial tool-label dictionary.

Fresh official item updates retain the admitted description rather than replacing
it with the protocol type. Existing historical rows display friendly captions for
absent purposes and exact old technical fallback spellings without rewriting
stored history. Actual assistant-authored prose, pending/partial/errors/red rows
and technical detail disclosure remain unchanged. Concise user-facing progress
guidance is descriptive, not a new execution or reporting prerequisite.

### Compact human steps and direct diagnostic copying (2026-10-28)

The existing AssistantMessage formatter owns both fresh and retained activity presentation. The status mark remains truthful; the category glyph is replaced by the retained canonical row ordinal (one-based, matching local work-report row order), so appending later rows does not renumber an existing row. The collapsed caption is one elided human line. Its original disclosure expands only the human description, outcome and available actual failure message. Technical commands, JSON and protocol fields are never rendered in chat. Original canonical history/payloads are unchanged. Hover Copy snapshots the complete human description and outcome; the persisted Assistant preference `copyTechnicalDetails`, false by default, additionally copies the original payload. The same row/payload/view-model checks protect the clipboard action.

AI Preferences owns the single Diagnostics access: direct current-or-last work-report copying and direct connection/context copying, with a short accent-colored check only after the existing clipboard write returns. No report popup or raw context panel is displayed. Copies retain the report's own scope/revision/lifecycle rather than claiming a live view; technical connection data comes only from already published properties, never credentials. Current Session/project guards fence reentrant capture. The Clear button starts a new conversation for the current project while leaving the ChatGPT account connected; the underlying logical discard, provider retirement, archive durability and error semantics do not change. Header and composer labels identify Clear, Show actions and Connect/Cancel directly.

Prior art: the existing AssistantMessage disclosure/copy identity guards, Preferences Assistant Settings category, sidebar clipboard button and transient feedback, Session-owned clearHistory, and connection dialog's exact outgoing-context consent capture. This is a presentation change, not message rewriting, history migration, tool admission, error reclassification or a privacy-boundary change.

Human detail also retains the original host/core error, plan, question, project-tool and trial row text, plus direct human failure messages and the original authority-decision explanation. These established carriers are deduplicated with purpose/outcome text; arbitrary command/unknown activity row text is not a human-data fallback. Copy fences its captured text, kind and status as well as row/payload/view-model identity. The Diagnostics heading owns the technical-copy checkbox and both copy buttons. Header icon/text changes apply only to connection roles: the signed-in avatar keeps its original full-cell centered label, and Show actions uses the original content/background/padding size calculation rather than a fixed content-width clamp.

The expanded human block contains descriptions and actual failure reasons only, without repeating its short caption or generic status words. Default Copy includes both short and full human text. Omitted or label-equivalent purposes use a longer truthful intent explanation from the same native C++ presentation table as the short label; this never claims completion. The existing read-only VM presentation bridge preserves the desktop/WASM boundary. An actual `project_required` code has a plain prerequisite explanation even when its result has no message field. Supplied purpose, original human row carriers and actual error messages stay literal and deduplicated; technical bytes remain opt-in copying only. Clear icon/text use the original button's enabled, hover and disabled foreground rules rather than a permanently muted color.

### Lightweight retained-history presentation (2026-10-28)

The FIRST Rows/RowTableModel projection now reads only the requested role and announces changed original display roles/rows. Its reentrant latest-source loop and Qt row transactions remain; model snapshots contain only lightweight display fields, not recursively converted canonical diagnostics. Collapsed activity rows carry identifiers, kind/status, brief action identity and attachment labels. Full human descriptions are fetched by canonical row ID/kind/status only when expanded or copied, retained only by that visible expansion and released on collapse/reuse. Explicit opt-in technical copying separately encodes the original canonical row at that gesture; row/account/project/generation checks fence both lazy reads. User/assistant message text and canonical history/report evidence remain complete. No history quota, truncation, second full message store or virtual-view replacement is added. The actual effect on latency still requires reached measurement.

Show actions uses the same inner padding as Clear, Clear's icon matches the eye's size, and only the chat scroll indicator moves to the sidebar edge; message/composer geometry is retained.

Message projection is an explicit messages-only constructor policy, not inferred from canonical backing: selected-file, skill and source rows retain their own original roles. Both pending and sent attachment labels use the same ApplicationInfo decimal-KB formatter (1000 bytes per KB), while actual retained byte counts/admission remain unchanged.

Attachment lists use one full-width line per file below the actual message text in both pending composer and sent history, with a larger first-file separation and ordinary label line height thereafter. The existing chooser/drop/removal, admitted identities, shared KB formatter and pending-versus-consumed behavior remain; moving their presentation does not remove task admissions or sent snapshots. An empty literal user text has no fabricated visible placeholder.

A submission may contain literal empty user text only when actual admitted pending files exist. Composer and VM share that distinction; the portable controller likewise accepts empty text only with admitted selected handles in its original context. No placeholder instruction or separate transfer wire is introduced. Empty attachments-only input does not become a scientific objective or authorize project mutation by itself; an independently proven existing task remains authoritative. The product's six-files-per-message rule counts pending draft attachments plus newly chosen/dropped files before admission and is rechecked before sending. It is independent of the retained selected-file collection policy, sent history and OpenAI limits; excess selection preserves the existing draft rather than silently dropping files.

### App-created session metadata browser (2026-10-28)

The original connection owner pages the bundled0.162.1 `thread/list` API with explicit updated_at/desc and all pinned source kinds (historical app-server defaults can be vscode). It positively identifies an Edi-created thread for discovery and exact-target Archive using its runtime-recorded creation-time originator; names and a shared source kind do not grant ownership. Existing workspace, skill bytes and genuine account/project/input associations are separate scientific-resume prerequisites, so deleted old workspaces or disabled skills do not hide historical metadata. The existing RecentProjects DataTable/dialog/button conventions supply numbered name/date rows and Archive. A page size never becomes a total-history quota, and an empty filtered page does not erase its next cursor. Session-operation errors remain local presentation errors, not invented authentication expiry.

Archive inspects the exact original thread without turns, refuses active or linked-session state, rechecks the existing current operation boundary and consumes the correlated exact-ID archive acknowledgment. A row is not removed merely because it disappears from one page. No thread/delete, global profile mutation, rollout-path override, replay, project edit or full runtime-history hydration is introduced. List/operation continuations bind account, current project, transport generation and original browser epoch. Exact-ID selection/resume and restart/cache management extend this same owner in the following unit; this metadata/archive checkpoint alone does not claim those behaviors or runtime qualification.

Pinned protocol: https://github.com/openai/codex/blob/092d3acd6bec3e3a14bdc7e7a2810ab628ab759d/codex-rs/app-server-protocol/src/protocol/v2/thread.rs and thread_data.rs. Runtime logs are local; this feature does not promise cloud-only history.

The session dialog retains an explicit content width even when no owned rows are available; Refresh and pagination sit beside Close in its original footer. Empty metadata is a display state, not proof that historical sessions do not exist. While the account is being confirmed or other work goes on, the list counts as loading and is read as soon as it can be; a list, a session or an archive that cannot be asked for says why. A list whose project, conversation or account changes before its answer is asked for again, and the titles go with their account. Pending attachment removal stays immediately after the filename/KB label while long labels elide within the available row. The original AI working/Stop group is immediately left of Fit/opening progress, with the same actual work and press/release owners.

Review51 closes the shared-owner seams: Rows announces only adjacent rows with the identical actual changed role set, advancing announced state per emitted span so reentry cannot swallow an unsent update. Known instruction reads, typed read/list/search descriptions and the existing explicit purpose marker are resolved lazily from the canonical backend row; raw commands/actions remain absent from GUI payloads. Widget discovery preserves QObject-first and visual DFS encounter order while independently visiting each visual node once; duplicate-name checks and every live currentness predicate remain uncached.

An explicit Clear captures the composer's actual text revision under an original intent token and announces only a new successful logical discard. The composer clears that captured unchanged draft on the matching success, retaining text typed during deferred/refused Clear. Ordinary project/context conversation retirement does not clear a draft. Archive durability remains a separate truthful owner.

The assistant's manual line-segment Estimate continues through the FIRST whole-table Id from position operation in both modes. Show ON uses its original named button and existing physical reveal/input checks; Show OFF invokes the same prepared native naming owner. Estimate and naming retain separate ordinary Undo and once/current-member ownership, and any refused/uncertain naming reports the completed Estimate as a non-atomic partial prefix without repeating it. Polynomial/Chebyshev and automatic estimation keep their existing semantics.

Session footer buttons use the FIRST themed EaElements.DialogButtonBox and its established compact horizontal content convention, retaining normal adjacent spacing and Close semantics rather than mixing a platform-default footer. Attachment lines use explicit text-derived label width in a left-to-right Row, with two actual font space advances before the original remove receiver; a layout preferred width alone is not a maximum and must not push the cross to the line edge.

Session metadata operations require the existing scientific/request safe-idle conditions while the authenticated helper is Live. OutputOwnerState::Released is a destructor/drain proof and cannot describe a healthy connected runtime; requiring it before list/read/archive prevents every real request. Releasing/disconnected helpers remain ineligible, and no operation kills a healthy runtime to manufacture idle.

A model reset can leave the ordinary ListView/Column geometry pending after Estimate returns: app17 retained the same usable Id-from-position target at y411 on admission and y508.5/unusable before its first input. The FIRST reveal owner now settles the captured owning group's actual tables through Qt forceLayout/ensurePolished, then its same inner-to-outer ancestor chain, before recomputing real clipping/reveal bounds. Each callback rechecks the original target/group/model/ancestor/current call; no property, delay, retry or earlier scientific operation is forced/replayed. This covers original model-driven group layout, not only one button or point count.

Session browsing loads an initial runtime page and prefetches when the original virtualized table approaches its scrolling boundary; it automatically advances empty filtered pages and rejects repeated cursors, with no More control or total-session quota. Archive keeps the original centered icon receiver. Names are metadata, not a prompt dump: the supported thread/name/set uses the existing semantic project title (or a concise neutral pre-setup name), never another inference. Legacy display captions strip technical context suffixes before first-line/word-boundary shortening; the 80-character caption is presentation-only and does not alter retained raw logs. Exact correlated metadata acknowledgments retain their normal account/transport/browser ownership.

A new session is named when its first turn ends, not when the thread starts. The runtime runs requests for one thread in order, and renaming a thread that has no turn yet first writes it to disk. That took about 3 s on an idle machine and more than 10 s in the model matrix, and the model settings update queued behind it, so connecting failed its 10 s readiness check. After a turn the thread is already on disk and a rename takes milliseconds. A session closed before its first turn stays unnamed, which is fine: it has nothing to restore. For the same reason a thread without a turn is not on disk, so a reconnect (a new Share after attaching files, for example) does not try to resume it: the runtime would answer that the thread is not loaded. It starts a new thread instead.

User-message bubbles use the composer's existing appBorder token, retaining the separate original jump highlight. Chat Markdown tables retain semantic Qt Markdown, selection/copy and the original half-pixel rule thickness; the passive scene-graph decoration draws only an outer frame and horizontal row rules, never column separators. Alternate rows blend four percent white over the actual painted chat background supplied by the panel, so both themes use a lighter relative shade rather than an unrelated panel token. Raw text, other app tables and geometry are unchanged; equation rendering remains a separately unresolved native renderer choice.

The owner's two-tone clarification paints both Markdown body-row tones above the actual chat background, not one transparent row. The display palette adds five and thirteen 8-bit channel steps respectively (with normal channel clamping), preserving a visible eight-step alternation for the pinned light/dark chat palette; the old uniform four-percent white blend is superseded. Header and themed outer/horizontal rules remain. Explicit clicked HTTP/HTTPS URLs go through the FIRST panel link dispatcher to Qt's normal external browser service, independent of scientific idle/consent. Fixed scheme/authority/control-character checks keep file, javascript and other application schemes out of that web route; edi/report links retain their original owner checks. No backend message rewriting or new permission/dependency is introduced.

A session row reads and validates the exact original runtime metadata, then uses the existing helper retirement/output-release/ResumeCheckpoint bootstrap for cold resume of that ID with current captured instructions. The dialog dismisses only after the runtime confirms the original ID, current account/read-only policy and actual settings. New display rows carry their real backend thread identity. The FIRST AssistantHistoryArchive selects a per-thread cache target only after that confirmation; unrelated or unassociated legacy transcript is never displayed as a fresh model conversation and never injected into provider input. Missing old app activity does not prevent the real runtime conversation from resuming. Selection alone does not replay a native call or grant old-project scientific authority; current project/disclosure/native receipts remain the admission owner. Durable last-connected/project/input restoration and cache-only cleanup follow through these same owners.

Review57 closes the metadata callback class: request admission/return, optional-usage preemption, row publication and UI signals retain original receiver/State/account/transport/browser proof before any later access or cleanup. Naming has a real in-flight RPC identity, confirmed metadata comes only from its correlated ACK, and late/refused attempts cannot erase a newer one. Optional naming cannot clear a transport failure. Existing usable semantic names outrank setup fallback; genuine provided project-title edits may replace them. Technical/ambiguous path or JSON candidates use the neutral display fallback, and Qt grapheme boundaries keep shortened captions valid Unicode.

AI Preferences History clears only the FIRST local app chat caches through AssistantHistoryArchive's full-snapshot logical-Clear revision barrier. It neither invokes runtime Archive/new-conversation nor deletes projects, reports, session associations or sign-in. Existing rows are hidden from the lightweight view and excluded from later cached snapshots while remaining canonical backend evidence; new rows are unaffected. All generated per-thread/draft targets and the legacy cache receive ordered empty snapshots with includes-initial set, preventing delayed initial merge or an older worker from resurrecting cleared display. Completion means actual durable revisions, not merely queued work; failures remain explicit.

The existing provider QSettings group keeps only compact actual thread/account/project/source/draft associations, not another transcript. Actual acknowledged/bootstrap/native-settled boundaries refresh the last-connected intent. Normal restart or selection cold-resumes the original ID after a current-account metadata-only read; project restoration uses the original AppState unsaved-changes/Open route and exact saved location/physical identity. Current instructions are freshly staged; old skill hashes are provenance, not a blanket veto. A changed disclosure returns through the original consent dialog. Original selected files are reopened through the same regular-file reader, with canonical/physical identity, name, byte length and SHA-256 verified before preserving their opaque IDs. An isolated original Controller restores consumed markers in ordinary six-file batches, keeping the pending-message cap separate from retained task bytes; no user message or scientific operation is replayed. The composer preserves its own pre-selection draft and restores the target only after real thread confirmation and unchanged editor revision. Explicit Clear/sign-out retire last-connected intent without deleting historical sessions or cached evidence.

Legacy activity is associated only by an exact recorded work-scope/attempt whose existing thread anchors agree. This brings assistant text and native activity along with their genuine user turn without chronology/title guessing. The original global archive remains alive until its asynchronous initial prefix is merged, so early selection cannot strand its rich rows. New live rows also retain actual provider item/turn IDs. If no rich app cache exists for a resumed thread, the pinned metadata owner pages thread/items/list for that exact current account/thread, preserving runtime provenance and private reasoning exclusion. Original rich app rows win; runtime records never fabricate nativeOutcome, delivery receipts, Undo or scientific authority, and no history is injected into a new turn. Cache clearing prevents delayed legacy migration from resurrecting old rows. The existing Clear operation is labelled New session because it preserves the old runtime conversation; local cache clearing remains a distinct Preferences action.

Review59 extends the original owners across the complete class: current canonical row IDs outrank delayed disk prefixes and each persisted ID is unique; only the actual live thread/turn/item/input owner may terminalize retained rows. Browser operations retain an explicit operation identity across deliberate transport retirement, so preparation/account/bootstrap/transport refusal settles only the original waiter. Current disclosure approval is reused only when proved (or narrower in the same project/account); other scope changes go through the existing consent owner. Cache clearing inventories the FIRST archive's actual Controls, including accepted unpublished writes and recovered paths, and returns durable revision barriers without taking the normal writer token. Failed barriers are terminal failures rather than endless busy; explicit retry drains the latest already-accepted post-Clear snapshot, preserving newer messages and actual failure evidence until committed.

The FIRST report worker freezes one document and encodes it once. Automatic capture no longer serializes the same full history on the GUI thread first. Its authoritative artifact lives under the existing app-local assistant/work-reports instance directory, outside native Save's replaceable project tree; the worker's exact bytes/hash are then mirrored to the original project's reports/work-report.json. Primary publication is latched before optional mirror work and mirror failure cannot change primary success or scientific authority. The mirror replaces only an earlier work report: a file with other contents at that name, or a link, stays as it is and the mirror is refused. Mirror admission freezes the original directory identity with an open descriptor and a revocable storage binding. The engine's project output writes the mirror (ADR-0039), and the file is readable by its owner alone. A copied project .writer is never borrowed or deleted. Changed/retired mirror destinations remain explicitly unconfirmed and preserve recovery evidence. Completed original bytes remain a current/last diagnostic view across storage changes, with their captured scope/revision; no extra report logger or native-file exclusion is introduced. The mirror and a Save take turns: the mirror waits while a Save holds the project, and a Save waits for a mirror already being written, at most one second in all, its retry included (ADR-0069).

Native desktop equations extend the FIRST AssistantMarkdown/PassiveDocument owner with original JKQTMathText/Common at immutable upstream9e9f0af8 (5.0.0). The verified source closure, the two libraries and the XITS fonts with their notices, is vendored under `third_party/jkqtmathtext` (README names the commit; the owner, 2026-11-04, replacing the earlier Pixi package); CMake builds only the files the formulas need, listed in `cmake/EdiAssistantMath.cmake`, and only in a build that carries the assistant (ADR-0023 §6). The files need Qt Gui alone: upstream's label widget, icons and image tools are left out, and small stand-ins (`cmake/assistant_math_qt`) answer the Qt Widgets headers the renderer includes without using, so no installer carries Qt Widgets; no browser, TeX, Python or Node runtime ships. The original LGPL2.1+ and XITS OFL texts accompany the app. Native rendering is a supported upstream subset, not a full-TeX claim; the existing Web surface remains literal and does not acquire Widgets.

The FIRST passive Markdown presenter captures math delimiters before Qt Markdown consumes escapes, while preserving fenced/indented/inline code. JKQTMathText handles actual TeX parsing (including its supported fractions, boxes, radicals, Greek/scripts and aligned environments); delimiter capture is not a replacement TeX parser. Unclosed, unsupported or physically unrenderable formulae remain complete literal source. Only after authored image objects are removed are locally generated transparent QImages registered and inserted; the resource loader still refuses every unknown file/network resource without any scheme-prefix exception. Images follow the current font/color/DPR and original document/revision owner; a delegate retains only its current math pictures and releases obsolete resources. Inline descent uses the native measurement and Qt baseline offset; display equations have their own centered block. Existing selected Copy expands formula objects to their exact retained TeX, and whole-selection Copy keeps the original message; accessibility retains the raw message. No expression is executed or sent to another service.

Review60/61 extend these same session owners: an automatic restart performs only the original helper's initialize/account-read in an empty app-local metadata workspace before any saved-project Open or skill/context staging. Manual selection checks its current account first. Missing or changed saved project identity is reported for both paths without substituting or overwriting the association; deferred ordinary Open carries the exact selection and original Session-project owner. Saved consent reuse now proves actual skill bytes, stable enabled-source configuration, capabilities and selected-input disclosure as well as project metadata; missing/changed proof uses the existing consent dialog rather than forbidding conversation resume.

The project metadata in that proof compares each space group by its name and setting, not its IT number. The number follows from them, and a project opened from an example has none until it is saved; with it compared, every restart after the first save asked for approval again.

Legacy inference checks every available thread/turn/scope/attempt anchor for agreement, including contradictory explicit fields. Initial app/legacy loading must settle before exact-ID paginated runtime recovery; one rich row is not a completeness proof and one unknown legacy user turn cannot hide unrelated known runtime items. Exact app item/turn receipts win without guessing matches from text or order. Same-current selection settles only its admitted browser operation; independent history failure retains its own diagnostic and cannot release Refresh/Archive. Deferred original failure reconciliation captures its pending row IDs before transport retirement and requires those exact thread/turn/scope/attempt rows afterward; an unreconciled missing row remains an evidence gap rather than a successful empty live sweep. No new transcript store, replay, disclosure system, scientific authority or history quota is introduced.

Canonical Pixi provisioning is incremental developer work: task input fingerprints include the actual pin manifest and provisioner, and outputs include the complete staged closure and receipt. Unchanged tasks are skipped by Pixi. An explicit/offline task invocation independently verifies the previously accepted exact file hashes, pin, script identity and required executable modes, then reuses it without downloading or extracting again. Changed or missing closure members refuse rather than being silently repaired; pin/script changes use the original checksum-verified package path. Unrelated manifest edits refresh the math manifest bond after verifying the same closure. No provisioner or installer Python becomes an application runtime dependency.

Review62 closes the original native-math presentation entrances. Before cache/parse/tree/layout, a conservative local renderer budget bounds source units and every recursion-capable grammar token (instructions, braces, scripts, brackets and math delimiters), not just balanced brace depth. Ineligible presentation retains complete literal source; neither message retention nor scientific work is refused. A native parse must return a tree AND an empty actual parser error state; partially recovered/unknown/incomplete formulas cannot become plausible truncated images.

Qt remains the Markdown semantic owner. Original inline destinations/reference lines are not tokenized; other protected metadata is restored in the parsed formats. Parsed code-block/inline-code formats restore exact literal tokens rather than generated images, including list/quote containers. An unmatched backtick cannot reserve later paragraphs, and display splitting happens only after semantic eligibility, not by rewriting Markdown container structure. Native formula text follows the surrounding font family/size/style, retaining original XITS mathematical-symbol fallback. Explicit source boxing remains explicit native semantics with the actual body-font line weight; no automatic box is added.

Inline placement uses the actual Qt Quick ImageObject contract: its baseline is image height minus the FORMAT font descent. Native drawing has an explicit measured baseline; a transparent padded/scaled image and its placement-only font metrics put that baseline at the same supported origin, including DPR rounding. The ignored baselineOffset property is no longer used. Ordinary native Clipboard/Selection publication is corrected only when the exact current editor selection, native plain fragment, owned mode and generated-image nonce in MIME all agree. The same retained-source mapping replaces formula objects in plain/HTML copy without taking other clipboard owners, swallowing platform selection semantics or exposing another row's data. Clipboard callbacks and resource/document/delegate revisions are rechecked; raw history, accessibility and passive resource denial remain unchanged. These are source repairs; native visual/platform qualification remains for the combined build.

Review63 extends the SAME initialization/account-read dispatcher across automatic startup, interactive login, retained resume and current-account notifications. account/updated reports mode readiness, not identity replacement: only the latest correlated account/read can compare actual managed identity. Superseded reads cannot restart bootstrap; verified unchanged-account reads do not erase the current catalog/thread. A bootstrap result waiting for that exact confirmation stays under its original transport/binding owner, while genuine null/different identity still retires authority. The existing local browser/report carrier records the mode, stage, request and comparison result without account credentials.

Target file/controller/disclosure/skill-workspace preparation now uses the original staging owners BEFORE the current helper is retired. A local target failure or consent cancellation leaves an otherwise viable original connection intact; known missing original attachments can be honestly omitted with their actual diagnostic rather than substituted. The existing consent dialog sees the staged target context, and only approved, still-current preparation transfers its resources/checkpoint and retires the old transport. There is no fake-connected recovery after a genuine transport/account failure. All original bounded preparation causes survive intentional retirement.

The original afterChanges/unsaved-changes owner has an optional abandonment continuation. Cancel, refused Save/Open, Save-As abandonment and superseding project ownership retire only the captured session intent; the ordinary Save/Discard workflow stays intact. One scoped original Open is distinguished from an unrelated/reentrant replacement, and explicit lifecycle retirement disposes its staged target. History requests are retired with their actual helper/clear/binding owner. A completed thread ID is no longer a permanent coverage memo: confirmed resumes/selections recover actual missing items by exact identity after current app-cache loading, without replay or eager all-session hydration.

Review64 keeps bracketed reference/link/image labels literal before Qt resolves them, preserving the same original identity for full/collapsed/shortcut references and their definitions. Unfinished backslash/display math protects the complete literal paragraph, including escapes, while later paragraphs remain independently eligible. Display equations use soft line boundaries inside the ONE original semantic block; they never clone list membership, heading roles, table cells or quote structure. Their transparent canvas centers the original native formula within Qt's actual current line width (including list/table indentation), and the same measured baseline/padding is retained. Whole source and ordinary partial-copy mapping stay original-source aware.

Prospective Controller preparation uses the captured ORIGINAL FileProjection and target-model survival to validate the staging operation. The supplied binding belongs to the future hook/adoption owner and need not already be State.generation. Restored inputs, original empty-project Create and native creation all share this FIRST factory; their hooks retain the intended binding and inactive-before-adoption checks. A reentrant owner/input/account/target replacement still refuses staging. This corrects the actual cold-selection “Native project attachment was superseded” postcondition without admitting a future controller early or changing native outcomes.

Review65 closes new-authority admission while account identity is pending without discarding accepted work. The FIRST CodexAgent outstanding-server-request map retains each original ID/method/params in arrival order; a deferred bit pauses new callback admission until the exact read confirms the same account. Re-emission consumes that bit before ordinary current-thread/item/receipt validation; resolved requests and genuine retirement remove the original entries. There is no second queue, service, timeout or protocol. All shared native preparation callers stop when that original gate waits, before any scientific effect or new native ledger admission. Existing native_owner/native_current and bound settlement paths remain usable for accepted outcomes. New user input keeps its unsent draft/attachments, including the actual before-wire reentry gate. Browser metadata/selection waiters and prepared transfers retain their original proof until confirmation; changed identity still revokes them truthfully.

Cross-project restoration now extends the FIRST Session::replaceProject PRE-adoption seam. The normal native Open/openCopy has loaded and constructed its target, but the old ProjectVM/conversation is still current. The exact pending session intent stages its original controller, inputs, complete disclosure and skill workspace there; failure returns before the old project is retired. Native folder/archive/read-only loader semantics and ordinary unsaved-change prompts stay original. The normal bind consumes that same staged controller/resources (with their prospective binding), and the original successful-Open continuation offers consent/resumes without repeating target I/O afterward. Pinned preparation lifetime, exact target/model/controller/operation and original Session replacement/path fences survive callbacks. Once the locally prepared project is actually adopted, that replacement is factual; no automatic rollback or premature runtime-resume success is claimed.

Already-issued browser metadata replies also remain in their FIRST request owner while identity is pending; a confirmed read resumes those exact replies rather than falsely failing selection or starting Archive early. An original pending selection is revalidated or settled explicitly. Sending cannot mix the old composer into an unfinished conversation transition; its literal draft/attachments remain available. Original Open admission also rechecks current idle/account readiness, while cancelling an uncommitted selection does not cancel accepted work in the old conversation.

The same request owner also retains an allocated-but-unwritten browser intent when optional-usage callbacks introduce an account check immediately before wire admission. No RPC or name acknowledgement is invented: same-account confirmation revalidates its original operation and issues it normally; stale owners discard only their own intent. Already-written replies remain distinct and settle through their original correlation. Model-settings and connection transitions wait for the same identity proof, while accepted native/result settlement is not globally fenced.

Review66 completes these SAME admission owners. An already displayed question keeps its actual human-wait/request and draft while managed identity is unconfirmed, for both text and offered-option answers. Its synchronous before-wire admission runs after optional-usage callbacks and before detaching/consuming the response owner. Stop, negative approval and accepted scientific outcome settlement remain distinct. Same-account confirmation reconciles the LATEST actual selected model/provider-default effort through the existing settings/policy owner, without replaying an older selection.

Cross-project preparation now retains the original loaded native Open target and its exact adoption/storage-bookkeeping continuation inside the existing SessionPreparation checkpoint. Required current disclosure is offered BEFORE Session replacement; Cancel drops only that detached candidate, leaving the original project/helper usable. Approval revalidates the original project/source/operation, then resumes that same native folder/archive/read-only Open and its original origin bookkeeping. The native target is not reloaded, no saved boolean manufactures consent, and a pending consent is neither an adopted Open nor a load failure. Original unsaved Save/Discard/Cancel choices stay with AppState.afterChanges. Target/controller/backing-root lifetime survives the asynchronous dialog; obsolete candidates release their own resources after the real target destructor. Actual partial adoption still remains factual if a later callback fails; no rollback or scientific replay is introduced.

Review67 brings Archive to the FIRST official runtime operation. A listed creation-owned exact thread ID, actual managed account/transport/operation and this app's real idle boundary authorize the original thread/archive request. Old cwd, projected remote status and a separate local descendant walk are not scientific prerequisites for Archive. Only the literal correlated empty acknowledgment confirms the captured target; runtime error/uncertainty preserves honest failure. Ordinary guarded refresh then discovers the runtime's actual subtree result rather than inventing unrelated row removals. Selection/resume still retains its separate scientific/current-project/disclosure checks.

The same-call Estimate → original Id from position input now respects the FIRST GroupBox's real height animation as well as table polish. Only an actually running, finite original height Behavior on the captured ancestor chain admits the existing readiness owner. Public QQmlProperty/QObject metadata identifies its exact target/property and original animation; native runningChanged/paused/destroyed signals resume or retire that same owner. No private Qt header, added sleep, clock/retry budget, forced geometry/scroll or Estimate replay is used. Once the animation completes, the same target is freshly polished/revealed through the ordinary route before its cue/press. Stop, manual ownership, member/page/ancestor replacement and receiver destruction still retire it. The existing fixed workUI geometry tuple also records background reveal refusals, rather than returning early solely because the tool is not a relation. Source repair does not establish actual ON completion; the correlated ordinary button outcome and all actual IDs still require runtime observation.

Review68 settles Archive's SAME recovery owners as its rows. A matching empty Archive acknowledgment or actual thread/archived notification marks only that known app-created ID archived in the existing association record and removes it only when it is the durable automatic-last target. Saved association/history/report/project evidence stays retained; automatic startup cannot treat that archived record as a fresh reopen instruction. An explicit future user selection remains distinct. Matching live thread, policy, question and recovery checkpoint retire without signing out the managed account or replacing the project. Actual subtree-ID notifications are handled before turn binding; unrelated IDs neither retire another conversation nor acknowledge an outstanding Archive. If a current child retires before its parent's response, only that original Archive request's expected current-thread transition is carried forward. Existing old input/RPC owners can still settle literal late replies without reactivating the archived thread or consuming a newer draft. Preference-write failure remains explicit rather than claiming durable removal.

Explicit NEW-project work extends the FIRST ordinary Create owner rather than introducing Close or another creation API. The typed create_project call captures the exact original ProjectVM-or-null, Session epoch, native call/receipt and immutable input collection. A modified original project was preserved through the existing delegated NativeSave/SaveAs owner and its actual completion before the original AppState.afterChanges guard; since 2026-12-14 the assistant answers the question about unsaved changes with Save (Closing the open project). Cancel, failed/unconfirmed Save, copy-only Save and unrelated owner changes cannot create a replacement; an actual earlier Save remains a factual partial effect. No automatic Discard is introduced. ON then reaches the same normal form and genuine OK; OFF invokes the same Session Create API only after that guard settles. Deferred guard entry is not synchronous creation success.

The existing prepared target/controller attachment is completed before the ONE ordinary Session replacement. This normal role checks the captured original owner and expected epoch transition, while the distinct compound/complete-setup empty-only predicates remain unchanged. Account, thread, objective, once/outcome evidence and original selected-file identities transfer through the same native attachment; the existing consumed-first partitioned restoration is shared so retained lifetime inputs are not resubmitted as a message or made pending again. Project-assistance 1.9.4 and the executable tool/runtime descriptions distinguish explicit NEW from filling/refining the current project. Metadata defaults, fresh destination no-clobber, initial save and honest adopted-but-unsaved outcomes stay with the original Session implementation. Actual ON/OFF replacement, SaveAs/cancellation and runtime input continuity remain qualification work, not source-level acceptance.

Review70 completes those original Archive settlement owners. Outstanding turn/start and turn/steer already share the original NativeReceipt map; matching actual retirement marks that receipt, not only the steer-only correlation. Late literal acknowledgments/refusals settle only their retained input evidence without restoring live turn/busy/account authority or consuming a successor draft. The same exact-ID retirement removes matching runtime-history requests/wait/cursor state, leaving unrelated coverage and canonical rows intact. A retired late page cannot keep a nonexistent read permanently loading.

Failed durable Archive preference writes are retained separately from ordinary browser refresh errors, keyed by their actual archived ID in the existing session lifecycle owner. A successful metadata page cannot claim that storage retirement succeeded. The current browser/report includes the unresolved cause; only a successful corresponding settings retirement clears it. Runtime Archive acknowledgment, saved history/project evidence and unrelated automatic-last intent remain factual and independent. These repairs are source-only until the combined asynchronous runtime checks.


The FIRST dependency acquisition owners move from cached developer tasks to genuine local Pixi source packages. A pinned API6-compatible rattler backend wraps the SAME qualified official standalone runtime archive; no community Codex CLI substitution or runtime switch is implied. A second recipe packages only the SAME upstream native math source/font closure for the original app toolchain to compile. Recipe pins are the sole acquisition inputs, with generated per-platform lock records; their build-only Python copy/verification scripts are absent from runtime dependencies and the installed app. Both packages use namespaced share/edi/assistant paths and relative, relocatable receipts. Signed/native upstream bytes disable package prefix rewriting and binary relocation. CMake reads package-owned immutable files and retains FIRST build-local content-addressed staging/bundle verification, never locking or writing into a hardlinked package prefix. Old acquisition tasks/scripts and every depends-on hook are removed together. Separate qualified dedicated-runtime inputs remain an explicit pre-existing development option and must be migrated through the same package interface before use; this candidate does not silently select one.

The package migration has now generated the actual Pixi lock for both declared platforms and installed the Linux source artifacts. The installed runtime executable/resource hashes and modes match the retained qualified official closure; all notices match the original authoritative tree, and the installed math member/hash closure matches the prior qualified source. Existing environment package bindings are unchanged; additional lock records belong to the new source/build dependencies. This does not claim macOS installation or an app link. Default CMake discovery explicitly chooses the installed receipt instead of reusing the old provision-task cache entry; qualified dedicated input remains an explicit separate option. Prefix discovery honors the actual Pixi environment while the original app compiler/Qt kit can remain independently pinned.

Review72 corrects normal Create's preservation ordering: the FIRST AppState.afterChanges opens its original unsaved-work dialog BEFORE any prior-project write. The assistant chooses its Save, which the user's choice of a new project allows (Closing the open project, 2026-12-14). Only the actual accepted in-place Save uses the existing own-edit/NativeSave outcome owner, then returns to the original QML continuation. The original needsSaveAs branch abandons this Create before opening SaveAs; no saved-result helper revives it. Actual Cancel/manual takeover or a replaced dialog/action retires only its matching Create, and completed prior Save remains factual. No new permission prompt, auto-Discard, second form or pre-guard write is introduced.

Review73 separates valid nullable account metadata from identity proof. A missing/empty expected or returned identity on a viable current managed connection retains accepted work and pauses new authority through the existing account-confirmation owner; it is not labelled a proved account change. New cross-helper session staging/checkpoints require a real nonempty original identity before retiring the current helper; an empty saved email cannot override a known current identity. Verified different/nonmanaged accounts still revoke authority. Existing account/browser diagnostics record only closed read-role, shape/presence, comparison and reached substage; shape, unavailable proof, saved/current mismatch, login-not-established, disclosure change and local processing no longer collapse into ACCOUNT_KIND. No credential/response dump or new account registry is added.

Generated project-name guidance uses the actual app-clock UTC suffix in the existing typed native_state projection; explicit names remain literal and all names still pass the original validator/no-clobber owner. Project-assistance 1.9.5 and refinement-strategy 1.4.8 retain original scientific constraints: new CW powder starts use native defaults and an eligible joint alignment group before a data-supported alternative starting offset, without resetting genuine calibration or accepted fits. These source changes remain unqualified until the combined actual app checks.

Review74 captures pinned official Turn.error and exact bound error notifications before terminal work-report freeze. The FIRST current history/turn owner retains only the bounded public message, closed CodexErrorInfo category, supported scalar status/turn-kind detail and actual willRetry/source/presence facts; additionalDetails, headers, requests and arbitrary error objects are excluded. Identical observations deduplicate within their actual thread/turn; terminal and notification carriers stay distinct. A retrying notice is not a terminal transition or a request for client resubmission. Optional capture failure records an evidence gap without replacing scientific outcomes. Failed/interrupted terminal snapshots retain their actual first available cause, or explicit absence, before clearing owners; completed native effects, original failure ordering and successor rows remain intact. Actual provider-error/partial-state qualification remains for the combined app checks.

The FIRST package recipes also declare the same official release's Windows x86_64 standalone payload, with original .exe/resource layout and Windows-native build command syntax. A dependency-only Pixi workspace/real lock supplies Windows metadata coverage without implying that the application's current bash/toolchain/installer supports Windows. Both recipes use the supported backend.channels field and keep one acquisition/pin/notices authority. Native Windows package execution and application/installer qualification remain separate duties.

Review76 carries the SAME nonempty original account proof through all saved-session preparation/checkpoint callers. A nonempty historical identity remains authoritative; an absent/empty historical value uses only the exact operation's already-captured verified original account, never a successor's current account. Cross-project Open, same-project preparation and the retained consent/checkpoint route therefore agree while keeping unavailable/mismatch refusal before retirement. Optional absent/null provider errors are terminal metadata, not new failed provider-error rows: ordinary Stop remains interrupted without an invented provider fault. Actual supplied errors still use the original bounded carrier in every terminal status and notification; failed-without-explanation keeps unknown cause and records actual error presence before report freeze.

Preferences adds public GitHub import beside the FIRST local source chooser. The explicit supported contract is a public https GitHub repository, tree/ref/directory or blob/ref/SKILL.md URL with a single-component ref; no private credentials, arbitrary git remote or repository-code execution is implied. The existing native HTTP service resolves an immutable commit/tree, captures regular companion files and verifies Git blob identities. Original URL/commit provenance is retained with the local snapshot. The same existing chooser token, input/source revision, physical source capture, full inventory/name/duplicate validation and configuration persistence admit it; cancellation/retirement cannot configure a successor. Downloaded bytes cannot register tools. Uncertain settings writes keep their potentially referenced snapshot for recovery rather than delete it. Existing source capture/resource boundaries remain in force; network/shape/validation failures use the original source error carrier. No Git/Python/Node/archive library or alternate source registry is added.

The two original Diagnostics copy operations now share one row with their current receipts/feedback, and History is last. The local source, enable/remove and built-in inventory retain their original owners. These source changes are pending the combined actual UI/network checks; the later procedural-QML-to-C++ migration remains explicitly deferred until current requested validation/matrix behavior passes.

### Single-Send consent continuation and stable disclosure identity (2026-10-28)

FIRST Composer/Panel/ConnectionDialog retain one captured draft/offer and consume that pending send before its one submission. They now compare an opaque backend identity owned by the existing `current_disclosure`/`same_disclosure` proof (or the original prepared-session disclosure), scoped to the original conversation generation, rather than exact serialized preview text. The preview and genuine UTC naming timestamp remain literal outgoing facts; a clock tick or readiness refresh is not new consent authority. Real account/input/project/skill/capability scope changes, draft/files/model/effort changes, Cancel and original offer retirement still invalidate the captured send. Readiness notifications revalidate the same owner and wait for connected idle state; actual submission retains its original backend disclosure check and ACK-only draft consumption. Source repair is not yet runtime qualification.

### Ordinary Reset preserves only the unsent attachment draft (2026-10-28)

FIRST `Session::closeProject` (the accepted AppState Reset continuation) stages pending attachments through the existing immutable selected-snapshot, Controller and input-cache owners before replacing the project. A one-use C++ handoff retains exact IDs/bytes/descriptors and excludes consumed history inputs; it is checked against the original receiver/project/account/file/window proof at attachment. Failure during preparation keeps the old project. Normal bind still retires the old helper, scientific receipts and disclosure approval; only the new null-project Controller receives the pending draft. No QML reset state machine, new attachment store, old chooser or scientific authority survives. The ordinary unsaved Save/Discard/Cancel path remains upstream, so Cancel never stages or consumes a reset. Source checks do not qualify actual Reset behavior.

The original `edit_relation` preparation also no longer performs an unused strict-string measurement of optional `purpose`. The shared schema/native-purpose validator remains the single owner: supplied metadata is validated, omitted metadata uses the native label, and every scientific operand/currentness/once check is unchanged. A source sweep found no other strict post-validation optional-purpose reader.

Review78's independent pre-admission gap retains that same pending offer through an in-flight guard until the FIRST submission owner returns an admitted row or a definite/uncertain terminal attempt. A typed local result permits automatic continuation only for the exact pending account check before any write; the actual before-write callback must have vetoed admission and removed all original unwritten row/receipt entries. Every other empty result remains unconfirmed and is never automatically retried. Correlated same-account completion explicitly wakes the original admission-readiness signal even if connected/state/model labels did not change. Draft/file ACK consumption and original backend consent/currentness remain independent, unchanged obligations.

### Original offered-row selection in Show actions ON (2026-10-28)

The FIRST C++ widget-input helper now opens the real ComboBox popup, retains its original content ListView, uses its public layout/position/itemAtIndex methods to expose the exact offered row, and moves the existing pointer to that row before a genuine press/release. Original option index/text, popup/list/row/window and native call membership remain current at every stage. Searchable alias choices enter the exact canonical text in the existing search field, then click that offered result rather than pressing Return. The alias adapter prearms its existing relation receipt immediately before that ordinary click and settles its actual outcome; it never follows a real activated/setText handler with another setter. OFF remains on the unchanged ordinary native operation. This explicitly supersedes earlier cue-only alias-selection wording for offered choices only; no forced popup/currentIndex, guessed coordinates, new QML logic/private Qt API or second picker is added. Actual physical-choice qualification remains pending the combined build/run.

The same physical-choice rule includes the original Free-header popup's Free/Fixed StateRow. The FIRST exact eligible-group receipt is prepared before that row's physical release; its existing `onChosen` is the sole caller of menu.apply. The adapter then reads the same per-member outcome/Undo receipt and does not invoke apply a second time. Original popup/header/filter/eligible membership remains required before release; only the actual consumed original receipt may explain its own popup closure during release. This brings the earlier cue/apply path to the same owner without modifying manual QML or OFF behavior.

Review79 closes the web import's original chooser on every refused/stale/terminal path by its exact token, independently of whether its old input proof still permits settings publication; it never clears a newer chooser. Busy Send/source/account changes may therefore reject old import admission without latching future Add doors. Overlapping parent/nested SKILL.md roots are explicitly unsupported and refused before download/staging, with an exact nonoverlapping-folder recovery message. Nonoverlapping package collections keep complete original companion trees; unordered prefix assignment cannot silently relocate a parent's references.

Review80 carries only the Reset's exact original `FileProjection` through ordinary context/usage retirement. Its permitted epoch is the value written by `usage_retire` into that proof before notifications; the reset never drops the account guard or re-reads an arbitrary successor account. A failed original null-target handoff detaches only its still-original stale Controller borrow, leaving any newer controller/context untouched. Pending restoration also excludes the original NativeReceipt's spent-before-write input and retained accepted/uncertain user-row attachments, even before ACK. Only an exact still-unwritten original receipt can prove a pending row never dispatched; ACK status alone is not that proof. Mixed new draft files retain their own IDs/bytes, while old issued/uncertain inputs keep their existing history/receipt status and are neither relabeled consumed nor reintroduced for replay.

### Original popup close is asynchronous (2026-10-28)

Review84 establishes that Qt 6.11.2 keeps the FIRST popup visible throughout its original exit transition. The existing physical-choice request now observes that exact popup's public aboutToHide/closed signals and retains its receipt until genuine closure; matching currentIndex alone does not fabricate completion. Choose/SearchChoice and their sibling dismissal owner share the same settlement. Original popup/control/index/text/window/serial/currentness, Stop/manual takeover, destruction and re-opening still fence late completion. No second selection, setter, forced visibility, disabled animation, sleep or timeout increase is added. Any mutation already made by the ordinary activated handler remains an actual applied prefix and is never replayed. The actual a40 refusal matches this reachable source defect; the retained report did not establish it as the exclusive cause of both clicks. Runtime qualification of this repair is pending.

### Preferences sizing reads intrinsic scalar dimensions (2026-10-28)

FIRST Preferences controlWidth measures original row ComboBoxes using implicitContentWidth/implicitIndicatorWidth and original padding/spacing, without accessing deferred contentItem/indicator objects while their own width is being computed. The web source dialog content follows its explicit contentWidth in one direction, rather than feeding its parent geometry back into the shared Dialog implicitWidth. Existing natural text measurement, translation, padding, control layout and shared styling remain authoritative; no fixed dialog width or warning suppression is introduced. This closes the reported source-level sizing cycles; actual macOS layout/warning qualification remains pending.

The follow-up removes an invalid assignment to Column's read-only implicitWidth; its legitimate explicit width remains the one-way content-width source. qmlcachegen alone did not detect this construction-time property error, so its earlier successful source check was insufficient to qualify actual Main loading.

### Startup resumes the saved runtime before admitting another turn (2026-10-28)

FIRST session associations capture the actual durable last ID before ordinary initial project binding can forget it. The single Panel startup request captures the existing draft once; temporary busy/account/file readiness waits continue on original state/readiness signals through the same saved-session selection owner. No timer polling, cached-row/title inference, new service or second transcript store is introduced. While that original intent remains unresolved, thread/start and Send cannot create a replacement conversation behind displayed cached history. Only a matching actual thread/resume releases the barrier; explicit Sessions selection, New session, sign-out, cancellation or exact Archive retire their own intent. Errors retain their actual cause locally and require an explicit next choice rather than silently starting fresh. Original account verification, project unsaved-work guard, disclosure consent, staged input identity and runtime policy proofs remain required.

The same input-record serializer preserves genuinely never-issued draft attachments added while waiting, alongside the saved task inputs through the existing partitioned Controller restoration. Accepted/uncertain/consumed inputs retain their original status; no turn is resent. Existing composer revision checks preserve newly typed text, and the report records actual startup target/request/attempt plus displayed and runtime thread IDs for diagnosis. The source proves the lost-readiness and unbound-fresh-thread admission edges; the owner's startup screenshots alone do not establish which edge occurred. Actual restart/manual-selection behavior remains to be qualified in the combined run.

### Web dialog intrinsic width and equation defaults (2026-10-28)

FIRST web-source Dialog now has an explicit ordinary Item content owner: its intrinsic width comes from the original Preferences control column, and the dialog's actual width adds only its existing padding. This breaks the feedback through the original footer's available-width/layout measurement; content wrapping determines height in one direction. No read-only Column assignment, fixed pixel width, new style or altered buttons are introduced. Actual Main construction and warning-free macOS layout remain combined-run obligations.

FIRST global agent guidance asks for unboxed equations by default, retaining explicit user/quoted notation and original history. The renderer initializes the upstream constructor's optional generic Fraktur fallback to the already bundled XITS mathematical family before that constructor probes fonts; an available actual Fraktur font may still win its original discovery. The original protected initialization mutex and parser/font selection remain upstream-owned. No font dependency, installed package edit, math-source stripping or rendering-algorithm replacement is added. Source is pushed before grouped build/runtime verification.

### Startup failure recovery and explicit replacement (review87, 2026-10-28)

The once-only automatic attempt no longer disables the original explicit Connect recovery. After a settled failed preparation, the user's Connect retries the same saved target under a new existing session-operation identity, with actual account/project/input/disclosure checks; it never replays a turn or scientific write. A failed association read has an explicit unavailable state distinct from a successfully absent last ID, and keeps fresh-thread/input admission fenced. Explicit retry may reread the same original store; verified absence permits ordinary Connect, while New session/sign-out retain their existing explicit fresh-context semantics.

The shared bind entrance now retires an abandoned automatic target and its durable last association on an actual unrelated Open/Create/Reset. The constructor's initial binding and the selected conversation's own captured original Open remain distinct. Per-thread history, files, projects and actual uncertain outcomes are not deleted, reassigned or replayed. These source repairs address the review's failure/lifecycle counterexamples, not an asserted cause of the owner's pre-e7 screenshot; grouped actual verification remains pending.

### Scientific offered-choice settlement and standalone aliases (review88, 2026-10-28)

FIRST prepared relation and creation receipts now retain their own before/after work identity. A published ordinary control may supply a completion proof only when exactly one closed Edit advanced its original edit record; nested unrelated edits and any later change cannot be adopted as that input's result. Alias and individual/generic experiment/profile popup currentness accepts that exact consumed/applied/published proof in addition to the unchanged pre-write predicate, retaining original call/account/project/window/member/Stop/publication fences. The original completion still checks actual requested values and performs its normal refresh afterward. No global unchanged-since bypass, second setter, forced option or uncertain replay is introduced; failed proof/publication remains an actual partial prefix.

FIRST add_relations admits standalone nonempty aliases, standalone constraints and combined declarations at schema, app decoder, core validation and visible dispatch. A genuinely empty request is refused. The existing engine still owns path/name/duplicate/Unicode/semantic validation and original declarations. Alias-only visible completion ends after its real append/id/parameter controls without a phantom constraint or extra Undo. These source repairs address the two established classes; actual visible delivery and scientific comparison await grouped verification.

The pinned font-specifier helper snapshots available families before registering bundled XITS on its first call. If that first result is empty, the renderer rereads the same helper after registration before choosing the constructor fallback. It does not invent a family name or acquire another font; actual cold-start warning behavior remains to be verified.

The original New session header action remains visible while disconnected, so a permanently unavailable saved association has a real explicit fresh-session escape without starting fresh implicitly or replaying inputs. Existing native admission/retirement and draft handling are unchanged. The existing local browser/report carrier also retains actual settings target, prepared/accepted resume target and before/after displayed-history owner/count; clearing the live pending target no longer erases this diagnostic provenance. It contains no transcript body or credentials and does not infer an old ID from cached rows. A successful response now marks the preparation stage as resumed, rather than leaving the stale awaiting stage. This instrumentation distinguishes the latest same-ID owner symptom's still-unproved target-versus-cache alternatives; it does not pretend to repair an unknown cause.

The finite type-choice escape also recognizes the actual replacement experiment from the same consumed/published receipt while its captured after-state remains unchanged. Ordinary setExperimentType replaces that member before the completed callback installs its result pin; pre-write/current checks still use the original member. No name/index inference, arbitrary replacement acceptance or popup-destruction exception is introduced.

### Exact applied editor identity, not epoch arithmetic (2026-10-28)

The earlier +1 condition was invalid: Epoch is process-global identity allocation, not a dense project edit counter. FIRST LivePreview now fills its existing AppliedResult with the exact editor identity immediately before its closed Edit and after its own note_edit, before Applied trace/Qt hooks. PVM completion compares its prepared before-state and its later post-publication state to those exact recorded identities. An unrelated edit before the application or during/later publication cannot be adopted as this receipt's transition; global allocations elsewhere are irrelevant. Capturing these identity facts invokes no observer and grants no extra write/API authority. Actual applied/Undo/partial outcomes survive failed proof capture; unchanged-since still rejects later scientific changes.

FIRST global task guidance also asks genuine missing essential probe/calibration questions early after small header/context reads, before expensive dependent setup. Supplied facts and actual known calibration remain authoritative; independent read-only inspection may proceed. No scientific fixed sequence, factory wavelength assumption or new app admission guard is added.

The existing automatic background-refresh follow-up within that same ordinary edit can extend only the original receipt's exact after-identity chain: its actual before identity must equal the prior owned after identity. An intervening external edit breaks the chain. This preserves legitimate native follow-up work without global token arithmetic or accepting arbitrary fresh state. The early-question guidance explicitly awaits the user's answer before dependent setup mutations/calculations; only independent read-only inspection continues.

### Exact accepted Share survives definite account waiting (review92)

FIRST ConnectionDialog retains only the actually accepted original offer when a thin backend admission result proves that ordinary connected account confirmation returned before signIn/context transition/wire entry. Existing readiness signals retry only that definite prewrite offer after actual same-account confirmation. Original backend disclosure identity and frontend owner/project/account/model/effort/draft/file guard remain required; new offer, Cancel, New, destruction, changed scope or uncertain/entered operation retires the old continuation. The existing Panel receives contextApproved only after that exact approval succeeds, then its original admission/ACK handling owns Send. There is no new Send service, latest-context autoapproval, blind signIn retry or input replay. Initial connection and saved-session preparation retain their separate existing paths. This private source candidate is not compiled, applied or runtime-qualified.

### Explicit pane presentation and initial saved display ownership

FIRST Main assistant toolbar requests the actual pane before changing its presentation preference. A visible native input sequence is retired truthfully before the pane can cover its target; an already-running fit is retained. A later genuine control request returns the ordinary workflow presentation, and terminal release restores normal ownership. This is an explicit manual request, not an unconditional pane-open loop or input through covered controls. Original serial, call/receipt, project, helper and lifetime checks remain; superseding the original sequence does not itself advance the user-input serial.

Initial archive display binds to the proved nonarchived saved target through the existing per-session history owner, rather than painting unrelated global rows behind a pending saved-session restore. Missing/unreadable metadata and the genuine no-last/global-history case keep their original behavior. This neither infers runtime identity from cached text nor qualifies an exclusive cause for the owner's restart symptom; account, disclosure, input and actual thread/resume proof remain separate.

### One global control contract and faithful offered-choice instructions

The FIRST app-native tool registry has one production delivery consumer: generic_prepare_thread builds developerInstructions (including EDI_ASSISTANT_CONTROL_GUIDANCE) before assigning assistant_native_tool_specs to dynamicTools; the same prepared instructions also accompany supported thread/resume. Internal native_tool_specs(false) use is size preparation, not another model delivery. Keep the common control contract and existing returned diagnostics unchanged, remove only its repeated description suffixes, and retain per-action arguments, IDs, ordinary ownership, no-replay/partial/Undo semantics. No admission, schema or capability changes. Public declarations do not create a separate runtime consumer.

The captured-skill introduction is emitted once before complete original declared bodies, with the same UTF-16/JSON byte accounting updated to match the actual assembled string, including empty inventory and every body newline. Body bytes, declared identity and hashes remain unchanged. Original selector/searchable alias/Free menu descriptions now match authorized physical offered-choice delivery: actual visible popup row, original prearmed sole ordinary apply, no second setter. Other numeric/text setter and visual-only file-load contracts remain.

Source-byte deltas are lexical measurements of exact source descriptions/instructions, not tokens, wire-schema extent or model latency. The production consumer audit and before/after measurement are retained with the private source unit. Scientific strategy remains in the existing supplied skill; no recipe, research veto, deadline or runtime-performance promise is added.

### Consolidated model-facing contract without capability changes

FIRST generic_start_thread retains one common control contract and one global task/science/privacy/currentness/once/partial/Undo contract, with its existing source/build provenance and complete captured skill bodies. Both current runtime preparation paths reach this owner; supported thread/resume receives the same prepared current developerInstructions. Internal native_tool_specs(false) remains size preparation rather than an independent model delivery. The existing registry stays the authority for executable names, argument schemas, native options and outcomes; no scope, admission, capability, transport or scientific operation changes.

Repeated Save/readback and relation-control prose has one authoritative meaning rather than copied paragraphs. Unique disabled-current-Save/no-extra-export facts, genuine input-scope user-line grammar and original-RPC collection receipt, bounded calculation-error semantics, SC selector ownership and assistant-fit result presentation remain explicitly in their existing tool contracts. The FullProf normalization paragraph remains intact globally; SC numerical/F-squared/type/fittability guidance remains in its unchanged scientific skill and native description. Original immutable-file/staging, calibration, missing-essential-question/wait, ordinary Create/Save, metadata, no-clobber, explicit scope and physical offered-choice sole-apply contracts remain.

No schema, default, named tool, currentness check, native refusal, retention or once/Undo implementation is altered. Runtime registration sizes/digests continue to be calculated from the actual constructed catalog. Source-fragment byte counts and a clause coverage ledger are retained with the private exact patch; they are not model tokens, latency, scientific qualification or actual runtime-delivery proof. Source publication remains distinct from actual model delivery, scientific/runtime qualification and latency evidence. Backend/QML migration remains deferred until the requested baseline behavior validates.

### Searchable offered choices own their actual search editor before text

FIRST SearchableComboBox declares comboBox.search as the original visible popup ListView header. Its ordinary onOpened focuses the header only when that item exists; popup focus can otherwise belong to QQuickPopupItem. The visible-input helper previously treated window.activeFocusItem as the search editor and refused before text when that actual focus was the popup scope. Actual app22 Sol ON add_relations retained two completed stages (append/name), then control_delivery_unconfirmed at alias.parameter.0 with QQuickPopupItem focus; it did not reach search replacement or offered-row scientific commit. These facts establish the failing predicate, not which earlier Qt/layout focus transition produced it.

The same helper now polishes/layouts that exact original popup/list, resolves the unique search field in the header's visual subtree, proves same popup/header/editor/window/visibility/current request, and ordinarily clicks that real editor when it does not already own focus. Searching the header's subtree allows a layout to place the field above the wrapped no-match message. Only actual resulting keyboard ownership admits existing exact search-text replacement. The original offered row is then revealed and physically selected through its original prearmed sole ordinary apply. There is no forceActiveFocus, currentIndex setter, second acceptance/Return, increased timeout, blind retry or replay. Existing request/native receipt/own-edit/Stop/manual-input/lifetime guards, original option identity, popup-close settlement and truthful partial prefix remain. Genuine manual input or active composition refuses without overwriting; existing foreign input on the original paced popup retires its request. A retained view-only filter is not falsely classified as a new manual edit solely because its text differs from the requested query. Ordinary nonsearchable choices and OFF operations are unchanged.

Source-level ownership repair does not establish the exclusive cause or actual runtime correction of the observed cell. Qualification must reach the original popup focus and actual offered-row commit, including cancellation/retirement and failure, before a behavior claim.


### 2026-10-29 — internal first-history-row lookup used by the original publisher

The FIRST `AssistantViewModel::State::publish` native-purpose/outcome and metadata-inheritance passes need the same original first equality match. The internal `app/src/assistant_history_lookup.hpp::detail::FirstHistoryRowLookup` now owns only that publication-local lookup and is actually used by both original passes. It borrows the original QJsonArray by const reference; no row/canonical snapshot/store, QObject, persisted index, QML/public/install API or native authority is added. It is noncopyable/nonmovable and remains on the publish stack before the original render/queue/swap boundary.

Its optional string index preserves the first duplicate/empty/Unicode match; missing and arbitrary nonstring IDs use the literal original QJsonValue equality scan. Constructor allocation failure discards a partial index and falls back rather than veto publication. The normal indexStrings=false case skips work when an empty prospective publication needs no search. This is not a fault-injection entrance or permission to retain the helper across mutable history/event loops. The unchanged publisher still owns original record strengthening/freezing, full metadata inheritance, error/report_only/capacity fallback, original receiver/currentness and actual memory/durability outcomes.

Independent C++ characterization can include this normal internal production helper and assert actual expected first indices without private State access, friend/setter/test-hook APIs or a second lookup algorithm in production. That only proves pure lookup properties; allocation failure, native authority, reentrant retirement and full retention remain qualifications of the original public owner/caller paths. Source lookup reduction is separate from unresolved clipboard activation/availability and is not a measured performance gain.

### Dependent action replies and actual prerequisite state

A refused prerequisite edit can leave the free flags unchanged before a dependent fit. A later Undo does not make that earlier dependency correct. The shared EDI_ASSISTANT_CONTROL_GUIDANCE requires awaiting actual prerequisite replies and reconciling current applied values/free flags before dependent edits or Fit. Calculation/diagnostic availability does not establish those requested changes. Independent read-only inspections may still be batched.

This is the existing original-owner/partial/uncertain instruction contract, delivered through the original global developerInstructions seam. All original control-cause meanings, prefix/receipt facts, ordinary Undo, no uncertain replay, mode/privacy/currentness and genuinely missing-question rules remain. It creates no application-wide fit veto, extra scientific prerequisite, forced group, automatic retry, new queue/service or API. The inherited strategy1.5.1 peak-evidence and saved-metric clauses are retained unchanged. Source wording alone does not establish runtime adherence, viewport repair or scientific acceptance.

### Parameter reveal refusal: existing bounded observation

Review118's zero-prefix set_free refusal records successful Basic navigation, but the existing viewport branch combines absent viewport, unusable viewport and exhausted reveal attempts into one human refusal. No narrower actual cause is established. The FIRST widget_relation_reveal_refuse/work_latch_ui geometry owner already receives the exact computed cause and fixed original field/wanted/group/title/viewport/row/clip roles. Its early tool filter previously omitted parameter entries, so that bounded observation did not reach the report.

The same owner now admits an actual current parameter entry as well as its existing relation/background callers, capturing that entry identity and preserving it through the original observation's reentry checks. This includes scalar, batch and original initial-parameter callers without a second logger, store or tool-name routing list. No value, free flag, text, native model getter, new UI input or additional scroll is introduced. Existing same-call/receipt/project/account/helper/current-entry checks, fixed role bounds and diagnostic failure handling remain; no viewport predicate, budget increment, once-only prefix, refusal, scientific eligibility or action authority changes. This is diagnostic coverage only, not proof of a repaired viewport or the exclusive cause of the retained failure. The separate group-click disjunction remains unresolved.

### Original group expansion: retain the actual completion decision

Reviews116/118/126 retain a six-edit alias prefix followed by a failed Constraints-group admission. The original Navigate helper reports delivery, but the original completion predicate admits a missing captured group or one still collapsed. The actual event recipient, clicked emission and exclusive disappearance/layout/collapse cause are unproved. No longer animation wait, forced expansion, replacement control or alias replay is justified.

The FIRST group reveal completion now records its existing short-circuit decision through the existing bounded work_latch_ui owner: original header input unconfirmed, original group missing, original group collapsed, or expanded at the check. It retains QPointers to the actual field/title/group and their existing fixed-role existence/geometry facts, with the same exact entry/call/current-owner checks before and after observational publication. This covers the shared original collapsed-group consumer, not a named specimen or constraint. It does not synthesize another click, change a collapsed property, admit a new scientific action, alter the retained prefix/Undo, or claim that window delivery proves onClicked. The original refusal and success continuation are retained; source observability is not a causal behavioral repair or runtime qualification.

### Original Main lookup and layout admission

Review128 (hub `dbec92310dcf70cdf098e77f402cf0ac4868d774`) records an original Analysis-page delivery followed by a zero-prefix Main refusal. The diagnostic named pointer could be overwritten by an unrelated offscreen workflow because the FIRST lookup tested usability before proving expected-sidebar ancestry. The actual functional cause is not established by that wrong candidate; a later usable Analysis tab does not retroactively prove the earlier geometry.

The same lookup now pins the original workflow Loader/item/project/window, qualifies the actual expected sidebar ancestry and uniqueness before usability, and exposes only that qualified candidate to the existing bounded refusal facts. Main admission reuses the original workflow-loading lifecycle where pending, then the FIRST control-layout owner performs one captured original sidebar-header/ancestor polish pass before measuring the same target. It does not recursively lay out unrelated child tables. The same owner is used on already-selected Main and after its genuine click; entry/window/page and exact ancestry are rechecked after each ordinary polish callback. This is pre-input layout settlement, not replay of a scientific edit or a new retry/poll loop.

No checked/index/contentY/expanded property is forced, no time budget/sleep/limit is changed, and currentness/Stop/manual/uniqueness/clipping requirements remain. A still-unusable original target still refuses with bounded facts; no same-named successor is adopted. Original group post-click evidence remains a separate diagnostic, not an established collapse cause or claimed behavioral fix. Actual original control completion must qualify this source candidate; no whole-matrix or science pass follows from it.

## Saved-session transport is separate from new-message sharing

FIRST saved-session preparation and its existing resume checkpoint distinguish
local account/thread/project/input readiness from permission to share fresh
project information. Selecting a same-account retained conversation uses its
original account check, project association and ordinary unsaved-work/Open path,
then confirms the exact runtime thread and read-only policy. Selection alone
requests neither another Share dialog nor a model turn, and sends no fresh
project-context message.

The checkpoint records whether outgoing disclosure approval was actually proved.
A matching prior approval is retained; otherwise the captured local scope owns
authentication, skill staging and `thread/resume` only, without populating
`approved_scope`. FIRST new-message disclosure and native receipt admission still
require the actual approved current scope. Broader or changed data is therefore
not approved merely because the old conversation was viewed. Actual explicit
Share remains the original approval entrance. Account changes, scope/currentness
changes, New session, Cancel and uncertain-operation fences retain their existing
effect; there is no replay, new session service or transcript-derived authority.

Source changes require independent same-account selection, changed account/scope,
first real send and transition qualification; no runtime result follows from this
separation alone. Header New-session visibility is a separate owner change.

## Transient question and terminal-response reveal

FIRST C++ question/terminal publication requests the existing Main Assistant
sidebar through one transient presentation flag. Main binds that flag with its
existing visibility expression; it does not rewrite Preferences. A genuine manual
hide dismisses this request, while the pending question and original human wait
remain. A later readiness notification cannot reassert the same question's
presentation request. New native control reveal and context retirement release
the transient request.

The original structured-question owner validates its actual thread/turn-bound RPC and
enters `beginHumanWait`; the original native QuestionPending gate remains. Its
public question signal follows reveal notification. A still-owned control input
cannot be covered: public question presentation waits for its ordinary settlement,
retaining actual partial/published outcomes. A validated completed turn also
requests the sidebar before its final history-status publication, so the ordinary
final-question fallback restores chat without inspecting question prose.

For the stock pinned runtime, original process/thread configuration explicitly
enables its supported Default-mode request-user-input feature and registration.
The existing callback/question/answer owner is reused. The optional dedicated
runtime's closed catalogue and policy remain unchanged and are not inferred from
source presence. No runtime swap, new question tool/writer, prose parser or
scientific mutation permission is introduced. Actual advertisement, visibility,
manual override and question/answer lifecycle still require qualification.

The stock builtin admits its actual one-to-three-question batch through that one
server request. All question IDs, text and offered options are validated before
publication; existing cards appear sequentially and retain only actual answers.
Only the final answer submits the accumulated original-ID response, once, through
`CodexAgent::answer`. The same original human-wait interval remains open between
cards. The actual request call ID need not have a separate preceding public item;
a finalized conflicting item is still refused. Human question and answer text is
retained by the existing canonical history owner, without invented native outcomes.
Original input/account/window retirement rejects the outstanding original request;
confirmation-pending answers remain available rather than spending it. These are
source contracts, not proof of actual provider tool choice or user interaction.

The original typed question validator also requires a string header and boolean
isOther/isSecret values when supplied, for every member before human wait or
prefix publication. Omitted default booleans and legitimate nullable options
retain their protocol meanings. Unused presentation metadata does not escape
validation. This type check is not a new secret-input display policy.

## Requested mode changes preserve the entered action

FIRST showActions exposes the user's latest requested choice. The existing
show_actions member remains the effective mode for routing, resource admission
and all callbacks of an entered original native call. The callback-free mode
reconciliation runs only without the original call/pending/fit/Create/Save/widget/
helper owners, before the next native admission and during ordinary notification.
The existing pending-operation guard includes original widget/helper cleanup;
clearing native_call before widget_end is not a fresh admission boundary. Repeated
user changes retain the latest choice without superseding/cancelling/replaying
any entered action or changing scientific effects. The existing
native_state.show_actions remains effective mode; the public showActions property
is the latest requested preference. Ordinary terminal/manual takeover/Stop ownership remains.

The existing sidebar eye/text toggle stays enabled while connected. The original
AI status group duplicates icon-only eye immediately left of ordinary Stop while
the agent works, including with chat visible, using the same backend property and
original cancel call. Its label area keeps the existing chat-visible suppression;
controls do not acquire a second QML state. Theme/selected/keyboard/accessibility
and original Stop press-retention geometry remain. No runtime/rendered behavior,
current-action equivalence or latency qualification follows from source alone.

## View-only conversation recovery retains identity without approval

FIRST capture_resume_checkpoint now retains the already verified original
thread/account/project/workspace/backend scope for an authenticated durable
view-only session as well as an approved session. The current disclosure and
staged-skill identity must still match the original backend scope, with renewed
receiver/input/account/thread/workspace proof after capture. share_approved is
true only when the actual approved scope matches that same current scope. No
approval, provider input or history-derived identity is manufactured.

Ordinary transport failure can therefore preserve the original view-only
checkpoint before clearing live execution. Existing same-account metadata/read/
resume/policy checks own reconnect; fresh Send/native admissions still require
genuine current disclosure approval. New/sign-out/matching Archive/unrelated
project or scope replacement keep their original intentional retirement. This
repairs a source-reachable lifecycle channel; neither an owner's blank-chat
screenshot nor source inspection alone establishes its exclusive runtime cause
or completed recovery qualification. No uncertain earlier action is replayed.

Both stock skills/list and dedicated local skill registration now capture their
original local scope role: matching verified resume uses login_scope, fresh
preparation uses approved_scope. Inventory/path/bytes validation is unchanged.
The original role, receiver/input and staged identity are renewed before and
after publication. Registration never populates approved_scope; execution-time
generic_skills_current and actual new Send/native admission remain approved-only.
These complete source channels do not establish successful actual view/reconnect,
stock advertisement or changed-scope behavior without independent execution.

## Optional math/overlay failure stays local while streaming

FIRST PassiveDocument retains the same aggregate image budget. An unavailable
aligned-image installation now returns an absent resource for that formula's
complete literal-source fallback; unexpected per-span picture/layout/install
failures take the same local path. Previously admitted formulas and unrelated
Qt Markdown remain. Resource URLs are tracked and charged before installation,
so a failed Qt resource insertion cannot leave an untracked retained image.
The next original render retires these exact resources as before; no cache/budget
increase or remote-resource permission is added.

A wider optional math-stage failure restores remaining private tokens (including
metadata) to their original literals and keeps the parsed document. Only failure
to construct/recover safe semantic content uses the existing complete-source
fallback. Optional styling/table-overlay failure drops that decoration without
changing document text or formula resources. Native parser eligibility/errors,
image limits, source-copy properties, passive authored-image denial and original
receiver/document/revision checks remain. The reported screenshot is consistent
with the old fallback class, not proof of its exclusive trigger; streaming,
capacity, copy, replacement and decoration witnesses still require execution.

Actual structured-question answers use the existing user-row presentation with
literal human text and the original question turn association. This does not
fabricate a runtime userMessage/item/turn/start, consume attachments, create an
approval or weaken the generic activity text guard. The original per-card row
identity and final original-ID answer map are unchanged.

## Shared working-control diameter and glyphs

FIRST AppSizes.assistantIconExtent now takes the original composer Stop's
EaStyle toolButtonHeight ×0.75 expression. Composer actionSize aliases that same
token; its Stop diameter is unchanged. Both existing AssistantWorking instances
and original status buttonExtent consume the shared diameter. Working images stay
borderless; their existing variants, rotation envelope, timing and color remain.

AppSizes.assistantControlIconSize records the original composer Stop/eye font
expression (theme fontPixelSize ×0.75 ×1.25), used by those original glyphs and
their status copies. The icon-only status eye retains the exact common circle
while its background and one-pixel border take the existing Success badge's
AppColors.statusButtonBackground/statusButtonBorder tokens. Stop keeps the
original composer colors/hover/disabled style and no border. Existing requested/
effective mode, Stop dispatch, press retention, accessibility and status placement
are untouched. This is declarative source styling only; actual light/dark layout,
rotating-glyph bounds and both controls still require rendered qualification.

## Status boundary rhythm and borderless indicator size

FIRST assistantGroup counts spacing only between actually visible working/mode/
Stop items. A hidden AssistantWorking has zero allocated width and no leading
mode gap. The group's boundary before Fit uses the existing Fit spacing on both
sides of that separator; its ordinary outer bar margin remains unchanged when
Fit is absent. Existing separators, requested/effective mode, Stop receiver,
press retention and narrow-width item fitting are preserved; alternative grouping
designs remain previews, not an elected style replacement.

FIRST AppSizes retains the Stop/eye outer diameter and original glyph sizes. Its
existing one-pixel eye/Success border is named once; the borderless indicator
uses the resulting inner diameter. Both AssistantWorking consumers share it,
including a full-cycle robot bound: the measured ink rectangle is scaled by
inner diameter divided by its diagonal, so every rotation stays within that same
circle. No larger square-root-of-two envelope remains. Their variants, centering,
animation timing and colors do not change. Stop's explicit
border is already zero and FIRST ToolButton adds no inherited outline, so neither
its fill nor contrast/size is changed to simulate border removal. These source
bounds do not establish optical equality or actual rendered layout; light/dark,
chat-visible/hidden, Fit-visible/absent, narrow width, press retention and rotating
variant bounds still require genuine app qualification.

## Idle manual-takeover status presentation

FIRST Main retains its project/empty manual-takeover latch to preserve the user's
chosen project sidebar until explicit Assistant reopening. FIRST StatusBar no
longer treats that latch alone as an idle action: its group and Stop presentation
require genuine canCancel when manual takeover is the only reason to show them.
Working/showing-actions and original pressed-mode/Stop ownership keep their
existing visibility. No lifecycle latch, cancellation, reply, scientific effect
or restoration policy is cleared merely to hide a control. The source explains
an idle disabled Stop retained by this path; actual owner screenshot identity and
full rendered idle/active/press qualification remain separate evidence.

## Tight standalone display-math resources

The exact owner186 reply at actual DPR2 on app36/source5f3c reached the original
aggregate generated-image budget: thirteen images used2096592 of2097152 bytes,
leaving nine later inline delimiters literal (root-owned diagnostics
app36-owner-table-dpr2/RESULT.json and DOCUMENT.json). This is a reached ordinary
message capacity failure, not a parser, coefficient or scientific-data repair.

FIRST AssistantMarkdown now centers an exact standalone display token through
its SAME original QTextBlockFormat and installs a tight baseline-padded native
image. Only horizontal alignment changes after successful image admission;
paragraph/list/heading/quote/table-cell identity and every other block property
remain. Mixed-content or whitespace-bearing blocks retain the existing full-line
canvas and soft-boundary path. No paragraph, spacer object or copy token is added.

Original parser/error eligibility, measured baseline/DPR scaling, authored-image
stripping, passive resource denial, aggregate/per-image bounds, local fallback,
original source/selection copying and receiver/document/revision ownership remain.
The budget is unchanged; larger valid messages can still reach its honest local
fallback. Source alone does not establish repaired rendered output, optical
placement, streaming/copy or table/list qualification; those remain actual checks.

## Stop painted body and unchanged interaction circle

FIRST composer and status Stop retain their original implicit/hit diameter and
original glyph sizes. Only their centered Rectangle paint uses the existing
assistantIndicatorExtent: the eye circle's inner diameter after its original
border. Stop's border remains zero and fill/hover/disabled/contrast colors remain;
there was no extra inherited outline to remove. Eye geometry/border, working
full-rotation bounds and original mode/Stop/press ownership are unchanged. This
addresses outer solid fill versus inner-circle apparent size, not control behavior
or an elected status grouping design. Actual theme/hover/focus/disabled/rotation
optical qualification remains required; source dimensions do not prove appearance.

## Short faint existing status separators

Owner elects preview C only (hub H287e26350), superseding exploration of rounded
status surfaces or a taller bar. FIRST StatusBar's Fit rule defines the shared
short style: six-sevenths of the current theme font size, rounded to logical
pixels (twelve at the original fourteen-pixel font), with the existing theme-aware
appBarBorder at full opacity, matching the status bar's original top border. The existing Assistant rule inherits its height,
width/color and now opacity; both remain vertically centered.

No bar/group background, height, margin, status item, control receiver, requested/
effective mode, Stop/press, working animation or hidden-area spacing changes.
The exact preceding standalone-display math and optical Stop changes remain in
these composed preimages. Actual native theme/narrow-width/Fit-present/absent
rendering remains to be qualified; source style is not runtime acceptance.

## Account usage readiness and immediate presentation

FIRST usage starts a read after real thread bootstrap. Genuine bootstrap,
rate-limit notification and explicit popup refresh record ONE logical refresh
intent for the already verified account epoch and original transport generation
before temporary account-confirmation or physical-queue barriers. The issued RPC
ID is a distinct original transport owner. Reentrant triggers coalesce; required
work retains priority. Queue hints only attempt existing intent and never create
one after a terminal outcome. No polling, quota, disclosure or parallel service.

FIRST CodexAgent reports the actual optional-read disposition: Preempted by a
required write versus TimedOut by its existing deadline. Both retain the original
exact late-ID tombstone. Only Preempted retains the logical intent; a later genuine
queue-drain or confirmed-account continuation may issue a NEW read ID. Nothing
replays the retired wire. The original preemption loop blocks optional admission
during its callbacks, preventing a reentrant refresh from starving the required
write. The account-ready continuation is queued after required admissions unwind
and rechecks original receiver, account, transport/output generation and intent.
It cannot revive a retired account or manufacture a new request after timeout,
error, unsupported reply, uncertain delivery or transport failure.

The existing request preparation callback owns its exact ID before write reentry;
starting cleanup checks original ownership separately from admission readiness.
A fully validated response cannot publish through an outstanding identity check;
its logical read can wait for real same-account readiness instead. Actual error
responses remain terminal even during confirmation. Draft/file changes do not
retire an account-only observation; actual account/transport retirement clears
intent and old account visibility through FIRST owners. There is no inference,
project sharing or new approval associated with this optional account read.

FIRST usage QVariantMap supplies C++ loading/waiting/unknown/ready/unavailable/
unsupported/error state, compact caption and human status. Actual zero percent
is data. Last valid same-account observations remain explicitly stale during
refresh/error/empty readings. Unsupported requires actual method-not-found;
unreported windows are unknown. Existing sparse-update freshness is preserved:
a newer notification can leave a completed observation stale, without starting a
response-driven loop or claiming globally latest-snapshot linearizability.

The existing popup refreshes at aboutToShow and immediately binds nonempty status,
with a content floor from the label's own natural geometry. Original session/
weekly readings, percentages, account association and reset-clock timer remain;
that timer never polls usage. There is no new procedural QML logic. Automatic
first-open/priority/account/reentry/late-ID/error/stock-runtime/theme qualification
remains required; source alone is not runtime repair or exclusive owner-cause proof.

## Viewed draft identity versus disposable execution context

FIRST saved-session association now retains an independently proven viewed/draft
binding from a verified live Edi runtime conversation: exact thread, nonempty
managed-account identity/epoch, original Controller/generation and Project/model.
Cached transcript rows, global last ID and a text-only history fallback cannot
create that binding. Ordinary pending input edits may retire execution/thread
policy while this local binding retains current files, consumed markers, draft
and disclosure. Repeated add/removal, departure and ordinary close use the same
full association writer; changed selected inputs do not inherit old approval.

Real account retirement, unrelated Controller/project replacement, matching actual
Archive and successful explicit New retire the binding. The original ordinary
empty-project Create handoff can transfer it only with its captured original
same-thread/account proof. Source file identities/digests are still written and
restored through FIRST admission owners; unavailable inputs remain unavailable.

After actual fresh Share, an empty execution key with a valid viewed binding
prepares current instructions/scope first, then cold-resumes that exact runtime
conversation through original ResumeCheckpoint/schedule_resume_connection and
verified thread/read+resume. Controller/files/generation and the accepted offer's
scope token remain; retired execution policy/approval is never revived. A stock
loaded thread cannot silently keep an obsolete instruction workspace. Existing
pending Send waits without a turn/write until original account/policy readiness;
actual account mismatch, changed scope, New, Stop/retirement and input ownership
continue to fence admission. No cached history is injected as a new prompt and no
implicit fresh conversation replaces the retained viewed session.

The Share return records only the real captured context permission while its
exact known-account resume is pending; it does not report connected or admit input.
No second store/service, UI state machine, model inference or scientific replay is
introduced. Source alone does not qualify actual file restoration/reconnect or
claim all older display-history symptoms have this exclusive cause.

Existing browser work settles before cold transfer, through the same prerequisite
as manual selection; original draft readiness signals continue only an already
accepted Send. The old transport's history waiter/cursors retire through FIRST
retire_session_history before missing coverage is loaded on verified resume. No
read result, Archive acknowledgment or scientific outcome is manufactured.

## Native math font units at the original renderer boundary

FIRST PassiveDocument::picture preserves the actual surrounding font's size and
units while supplying a positive point size to the pinned native parser. The
original pixel-font entry reaches an upstream scaled-symbol path which calls
pointSizeF without inspecting units; a pixel font returns the minus-one sentinel,
so its actual0.7 symbol scale requests invalid minus0.7 points. This is a source
counterexample matching the warning, not exclusive attribution of a Mac log.

Use actual positive point size directly. Convert a pixel size through the same
original probe paint device's logical DPI (seventy-two typographic points per
inch); when size is unresolved, use existing device-specific native font metrics.
Nonfinite/nonpositive unresolved size keeps that formula's complete literal source
through the existing local fallback, never a guessed universal font or log filter.
The body QFont, native family/style/glyph fallback, DPR, baselines, source/copy,
resource cap and ordinary Markdown remain owned by their original paths. No
installed pinned source or dependency identity is rewritten. Actual native symbol,
point/pixel font, DPR and Mac visual/warning qualification remains required.

## Shared Stop square optical size

The original AppSizes control glyph token remains the eye's size. A Stop-only
shared token derives a modestly smaller square (eighty-five percent of that glyph
font size); both original composer and status Stop content labels bind it. Circle
paint/diameter, hit/layout target, color/contrast, border, margins, centering and
Stop/working/mode semantics remain unchanged. No per-instance override or new
procedural QML logic is added. Actual theme/native appearance remains subject to
ordinary visual qualification, not inferred from these source dimensions.

## Native math image placement uses measured font descent

FIRST AssistantMarkdown image placement resolves the original format font's em
size through its actual pixel size or QFontInfo's resolved pixel size. A point
font's line height is not its em size. Only the image format font is normalized;
the surrounding body font and unchanged native formula image remain original.

Qt Quick ImageObject positions the baseline using the format font's descent.
The placement owner therefore retains an actually measured covering font rather
than assuming a proportional size estimate plus one pixel covers formula descent.
Checked doubling brackets a covering font, then measured bracket tightening keeps
that proof. Initial requests/resolved em and every probe stay inside Qt6.11.2's
documented unsigned-sixteen-bit pixel-size domain before native resolution or
setPixelSize. The original stretch further bounds probes to representable signed
integer arithmetic in Qt's FreeType pixel-size-times-sixty-four-times-stretch path;
stretch is not changed. Point requests are preflighted using their own font DPI
metadata and Qt's point-to-pixel rounding before QFontInfo resolves the native
font. Both finite searches are bounded by this supported representation, not a
formula/message quota; no font-metric monotonicity is needed for the retained
covering candidate. Exhaustion, invalid requests or unrepresentable metrics retain
the complete literal source through the original local fallback, without clamping
the formula or sending an unsupported probe to Qt. Original currentness is
rechecked before document mutation after font measurement.

Padding uses the chosen font's measured descent, unchanged formula baseline,
width scale and DPR. Native parsing, source/copy mapping, semantic blocks, lists,
tables, centering, resource cap/cache, native families and ordinary Markdown retain
their FIRST owners. No guessed default font, cap increase, renderer replay, new
font asset or procedural QML is introduced. The source counterexample explains
unit-dependent placement and an insufficient-descent escape; it does not establish
the exclusive cause of the targeted missing sum. Equivalent-unit geometry,
scaled symbols, formula completeness, real fallback and native/Mac qualification
remain required before any runtime repair claim.

## Accepted Share survives its exact known-account cold transfer

FIRST viewed-session preparation may intentionally retire only the settled helper
and cold-resume the same verified conversation with freshly accepted scope. It
keeps Controller, selected inputs, draft, generation and disclosure identity, while
connected/input admission remain false until the original policy/account/resume
handshake actually completes. The ordinary account presentation previously became
an empty map in that interval. FIRST dialog/composer exact-email ownership then
retired the accepted Share/Send even though no input had been issued.

The original account getter now retains its already-verified public label only
for that exact share-approved viewed/checkpoint transfer: original thread/email,
account epoch, live Controller/project/model/generation, nonempty prepared
workspace and matching approved disclosure. It does not infer account identity
from a cached transcript, restore obsolete approval, change connected/readiness,
start an input, or weaken dialog/draft/file ownership. The existing captured Send
still waits for real verified connection/policy and dispatches once through the
original admission/acknowledgment owner. Actual account replacement, failed
transport, explicit New/sign-out, changed owner/scope, cancelled approval or
successor draft continue to retire the original intent through existing fences.

The retained42b run shows same-thread cold resume, real accepted permission and
pending literal input but no turn/start. The source exposes this deterministic
public-account ownership break; the run did not record the private QML intent's
retirement branch, so no exclusive attribution or repaired runtime is claimed.
Actual first-send Share, Cancel, same-account resume, changed-account/refused
resume, late draft/files/model edits and exactly-one input qualification remain
required. No QML state machine, repeated click, replay, new conversation, forced
permission or persistent account authority is added.

## Completed native Save links use the original retained link owner

FIRST AssistantPanel web/report dispatch still delegates local links to AVM
openReport. Captive assistant-report files keep their original workspace capture,
regular-file/resource limits and passive viewer protections. A saved project
DIRECTORY is a different artifact and cannot be opened by the file capturer.

The existing native Save record may now hold an optional immutable directory
proof captured only after actual committed active Save on its original live
project/account/turn owner. It records the actual destination, canonical directory
and native directory identity. Neither model text, provider history nor an imported
cached nativeOutcome can create that proof. Only original completed successful
save_project records of the same retained completed turn bind it into the FIRST
per-message report-link owner. Existing workspace ownership is retained there too;
there is no second path registry or persistent filesystem authority.

An explicit click in that retained completed assistant row may open only the
exact proven directory through QDesktopServices' normal native folder handler,
after canonical/native identity and regular no-link-directory revalidation. It
does not replace the current project, bypass unsaved changes, run a local file,
follow arbitrary assistant paths or authorize descendants. Unsupported schemes,
queries, missing/replaced/linked targets and all other local paths still refuse or
use the unchanged captive report-file path. Input/native operation admission is
unaffected. Optional proof allocation failure never changes factual saved=true.

Proofs are local to the original live retained-link owner and are not reconstructed
from cached/runtime history after restart. Archive-file and copied/exported output
links are not silently granted directory authority. Original successful directory
Save/Save As, multiple outputs/rows, old rows after a later turn, malformed or forged
paths, changed directory identity, cancelled/partial/refused Save and ordinary
native folder handling require independent qualification. Source alone is not a
runtime fix or a scientific acceptance claim.

## Verified runtime publication reuse without a duplicate payload

FIRST cmake/assistant_runtime.cmake still acquires its same target-scoped staging
lock and freshly verifies the complete installed input manifest, membership,
regular files, bytes, package/flavour/policy metadata and required executable modes
on every configure. Default notices remain package-owned. Explicit dedicated
inputs retain their original patch/source metadata and the same app-owned legal
overlay; its complete regular no-link tree is freshly hashed, including overrides
at the original destination paths. No receipt or timestamp is an authority.

The final sorted closure and original content-address string are derived from
these verified source hashes before a copy. An existing publication is verified
in place for complete membership, no links, regular files, hashes and required
executable modes. A corrupt published identity refuses and is never replaced.
Only an absent publication creates the original stage and copies the same payload
and dedicated legal overlay with original permissions. That candidate must match
the captured closure before the original atomic rename; copy failure or changed
source cannot silently publish a different identity. Existing readers stay intact.

The publication digest, immutable generated verifier contents/name, build target,
install/QtIFW/resource paths, signed bytes, versions and global-CLI exclusion stay
under their original owners. Old generated verifiers are not overwritten. Reuse
needs no transient duplicate complete tree, while verification remains mandatory.
No acquisition path, cleanup service, persistent authority, user-data deletion or
runtime Python is added. Actual default/dedicated unchanged-configure reuse,
missing publication, corruption/link/membership/mode/metadata failures, concurrent
lock and copy/space failure qualification remain required. Source alone is not a
cache-hit, reduced elapsed-time or repaired native build claim.

## Runtime sidecars refuse unsafe kinds before direct I/O

The explicit selected manifest keeps its filesystem spelling. Absolute caller
paths remain literal; relative caller paths receive only the original current
source-directory prefix. No lexical collapse or realpath resolves symlink/..
components or erases an absent component before the regular/nonlink check and
READ. Both operations inspect the same selected path; default find_file remains
unchanged. An unsafe terminal link or missing path still refuses rather than
falling back to a different valid manifest.

FIRST runtime staging verifies manifest and dedicated patch inputs as regular
nonlink files before READ/hash. Module-owned cache components are checked one at
a time before creation/use, and an existing stage.lock must be regular/nonlink
before CMake opens it with the unchanged function-scope zero-timeout lock. That
timeout alone cannot bound a FIFO open. Existing generated checker contents are
still immutable; kind validation precedes both reading and including them.

Before a missing-publication branch removes its original stage, the entire
existing owned tree must consist of ordinary directories/regular files with no
links. Unsafe roots/descendants refuse untouched. Fixed verifier.stage and native
header.tmp slots likewise refuse unsafe objects before writes; ordinary regular
stale temporaries may be unlinked then rewritten, avoiding truncation through a
regular temporary hard link. The header template and existing generated header
must be regular/nonlink before original configure_file; unchanged normal headers
keep its original content/mtime behavior. No arbitrary cache cleanup is introduced.

Build and install loaders validate the original cache/publication directories and
regular nonlink checker before asking CMake to read it. The original verifier
bytes/name, publication identity/contents, required executable-mode checks,
install directory/resource layout, signed bytes, lock scope and no-copy verified
reuse remain. Install's original checker include is guarded in the install driver
rather than directly opening an unchecked SCRIPT. No other runtime acquisition,
service, global CLI, package/version or scientific permission is added.

These deterministic preexisting-kind checks are not an atomic filesystem snapshot
against a noncooperating concurrent actor. Existing unsafe paths are refused,
never followed/deleted/repaired into valid cache authority. Ordinary source/notice
closure verification remains mandatory; no receipt/mtime shortcut replaces it.
Independent manifest/patch/checker/lock/temp/component/stage/default/dedicated,
regular-temp/reuse/missing-publication, install and corruption qualification is
still owed. Source alone is not a bounded fault experiment, cache hit, elapsed
saving or repaired configure/build claim.

## Current settings readiness observation is diagnostic only

FIRST thread/settings/update retains one fixed-key latest-attempt diagnostic,
with original receiver/project/controller/account/thread and transport-output
ownership. Existing workReportDocument exposes current selected preferences,
requested effort, verified-policy facts and output-owner state separately from
that attempt and from cached historical report evidence. The observation contains
no account identity, credentials, user text, paths, raw frames or refusal prose.
Missing request/ACK/notification/settlement remains not observed, not an invented
readiness or cause. A local selected preference never proves effective runtime
settings.

The original settings path records its actual early admission reason, returned
request ID, seen reply versus validated empty queue ACK/refusal, policy-validated
current-thread notification and ordinary settlement call/return. A notification
has no RPC correlation ID: actual thread/policy validation is recorded, not a
fabricated per-request applied acknowledgment. Provisional empty-ID capture is
allowed ONLY while that original settings request call is actually in flight.
Semantic ACK/refusal/validation-stage observations stay private until its actual
returned ID and original owner bind them. A barrier/already-current/dedicated
entry that issued no RPC cannot absorb an older reply. Unmatched/conflicting
provisional receipts remain unknown and are discarded when the call unwinds.
Diagnostics do not prepare/queue/write another request,
emit a signal, change clocks/policy/currentness, resume a wait or add a retry.

Each new inactive entry replaces only this bounded diagnostic value; deferred
reentry preserves the original admitted exchange. A scope-bound diagnostic flag
covers only its synchronous request call and clears on return/throw under the
original weak State lifetime check; it is never a readiness or network-drain flag.
Context,
account, input or transport replacement makes its original proof stale; it cannot
recreate execution authority. Existing failure paths may retain a safe closed
terminal category; unrelated later failures do not rewrite a settled operation.
Allocation/serialization unavailability is diagnostic absence, never a reason to
block or authorize work. This is an instrumented discriminator for the observed
model/effort pending boundary, not a causal repair or qualification. Independent
request/reply/notification/retirement and real-runtime verification remain owed.

## FIRST compact activity presentation moves to C++ (A1)

AssistantMessage's compact caption/state/explanation/outcome and activity
classification use one stateless internal assistant_message_presentation helper.
The existing ApplicationInfo singleton is the frontend entrance even when no
AssistantViewModel is bound; dynamic native captions still use the original AVM
nativeActionLabel owner when present. No QObject/controller, canonical snapshot,
message store, renderer, dependency, action or clipboard owner is added. Only
already exposed lightweight display fields are read; no lazy detail/technical
getter is called for a collapsed caption.

The original AssistantMessage translation context is retained, and the C++ QML
bridge marks the current binding through QQmlEngine's public translation-binding
API. Null assistant uses the original project-action fallback; original command
versus public status corroboration, decision precedence and unconfirmed/applied
unconfirmed explanations remain. Unused commandCaption and its running-label/
non-command activityLabel branches are removed, not revived as new behavior.

Full-human description/web purpose assembly, original-row lazy lookup, opt-in
technical copy, explicit user/Markdown source copy and delegate/pool/reset
lifetimes remain their original A2/B paths. They bind the same compact result
rather than duplicate its algorithm. Row privacy/projection, currentness, native
permission/action/scientific/Save/guide semantics and generated math are unchanged.
This is only the first compact presentation slice, not completion of procedural
QML migration. Independent unchanged-JS characterization must run before source
election; translated/null-owner/type/status and lifecycle regression qualification
still requires execution. Source or compilation alone is not behavior/full-suite
or task acceptance.

## FIRST compact bridge preserves JavaScript getter exceptions (A1 boundary correction)

The A1 value algorithm is unchanged, but its ApplicationInfo property reads use
Qt6.11.2's public QJSManagedValue boundary. QJSValue property/call APIs can catch
and return arbitrary thrown values; inspecting their Error type is not proof of
success. The existing owning engine's pending-exception flag distinguishes the
outcome, including throws of undefined/null/strings or ordinary objects. No caught
value is cleared/replaced, and no later caption work runs after a pending error.
Preexisting exceptions remain pending; the value-only helper needs no engine,
while the actual QML bridge uses its existing engine and creates none. This is a
separately qualified correction to the earlier reviewed A1 bridge, not unchanged
review carry or a new controller/permission/formatting policy. Native labels,
translation context and compact projection rules remain their original owners.

## FIRST compact capture follows guarded consumers (A1 read dependencies)

The public managed-value exception boundary remains, but it must not read an
unused field first. Capture commandCategory only when the command-caption branch
wins; capture command status only for command classification; capture item_id
only after an actual string decision. Fixed human kinds and decision captions
win before native-label lookup. Type is not fetched for an unrelated fixed-kind
caption. Native outcome remains an independent state/explanation dependency.
The pure value formatter still owns all returned classification/text/status rules.

The eager map cannot supply an actually lazy native caption to a later full-body
placeholder branch. That ONE live leaf now calls ApplicationInfo's normal lazy
native-caption entrance using the same original row payload/assistant. It shares
the compact branch's existing-owner lookup, not a second label policy or restored
JS/test wrapper. The existing AVM QObject slot preserves its original argument
conversion; no QObject/controller is created. Null owner and a genuinely empty
native return remain different values. QML otherwise keeps its original A1 delta,
and no full-human/copy/lifecycle or scientific action policy is migrated here.
Source239/244 correction and post behavior still require fresh qualification;
earlier218 review is not reused as proof for these changed bridge/leaf bytes.

## FIRST literal normalization and web captions move to C++ (A2a)

After the compact A1 presentation slice, AssistantMessage's consumed single-line
normalization and search/open/find web-caption procedures use the existing
ApplicationInfo entrance and the same internal value presentation helper. Strict
string types, the original UTF-16/trim/whitespace meaning, query-list precedence,
invalid/null handling and AssistantMessage translations remain. The original
engine JSON projection of retained query lists remains the serialization owner;
C++ invokes its public built-ins, without evaluating a new JavaScript function,
coercing QVariant strings or creating an engine. Caption logic lives only in C++.

The original lazy getter, full-human line assembly, human/default versus explicit
technical copy, clipboard/feedback, disclosure/pooling/reuse and current-row guards
remain separate A2/B work. Expanded description and copy use direct backend calls
to this one normalization/caption implementation; no canonical lookup, state,
controller, store, timer or eager payload role is added. Marking the C++ translated
binding uses the original public Qt owner. This finite source slice is not full
procedural-QML migration or runtime acceptance; independent unchanged-source and
post-source Unicode/type/query/language/lazy/copy characterization remains owed.

The serialization and every implicated property/index read use the public
QJSManagedValue boundary, not QJSValue's caught-and-returned exception convention.
The actual engine pending-exception flag is checked after each operation and is
never cleared/replaced: any original thrown value propagates, including a string
that looks like valid JSON or undefined/null. A returned Error object alone is
not misclassified as a throw. Preexisting errors stop reads without consumption.
Original query priority, guarded getter reads, nested JSON callee/receiver order
and normal Qt-sequence projection remain; no later fallback or caption is built
from an exception. This repairs the earlier221 candidate, whose private static
source-clear assumptions did not establish arbitrary exception preservation.

## FIRST Qt trim and positive-regex whitespace are distinct (A2a source preservation)

The original Qt6.11.2 normalizer trims both edges using QChar::isSpace plus FEFF,
then replaces positive Yarr whitespace runs. These are two different populations:
edge NEL is removed by the Qt trim owner, while interior NEL remains literal.
The C++ normalizer now performs those phases separately, reusing the actual public
QChar edge rule and retaining the original positive-regex population. This is not
a new general Unicode policy, global NEL replacement or QString::simplified.

The same one normalizer serves purpose/description/argument-purpose compact text,
search/fallback/projected query lists, open URLs and find patterns. Full/raw text
continues through its original unnormalized path. FEFF/separators, excluded
zero-width/obsolete separators, embedded NUL and other UTF-16 units retain their
original phase-specific meaning. Earlier238/239/243 and private223 claims that one
abstract ECMAScript population preserved both phases were incomplete; original55
remains a retained failed baseline, not an original product defect or a repaired
post result. Independent corrected original/post qualification is still owed.


### B3: preserve history attachment metadata admission in the existing C++ owner

Prior art is AssistantMessage.inputFiles and its actual widestSentFile/sentFiles/Repeater
consumers. Move only that procedural property body into stateless ApplicationInfo::
assistantHistoryInputFiles, leaving one declarative call in QML. The bridge uses its current
public QML engine and the established managed property/call boundary, never AVM canonical
reconstruction, JSON conversion, a new controller/store or a source-file reader.

Retain history metadata length32 from SelectedFileLimits::files, distinct from the composer
message_files6 policy. Original string length checks count UTF-16 units at Limits::id_bytes256
and SelectedFileLimits::name_bytes512; they do not add UTF-8 byte limits. Original kind/type/
truthiness, Number.isInteger, primitive field types, Number.isFinite/nonnegative bytes and
first-invalid-empty behavior remain unchanged. Arrays and array-like values use the same
property observations; no new array/object-class, status, account or canonical-membership
condition is added. Empty name/format, fractional bytes, negative zero, duplicate ids/member
references and extra fields retain the original behavior. Only original file references are
returned, in order, in a fresh current-engine result array.

Repeated container/length/field reads and original Number/push call evaluation order remain
observable. Use public managed property/numeric/call operations, original numeric index string
conversion and original result.push dispatch; do not cache getters, narrow counters, copy fields
or evaluate a JavaScript replacement function. An accessor/call/coercion throw remains pending
rather than becoming an empty result, including non-Error thrown values. A returned Error object
is not a throw. No new hardened dynamic-length bound is introduced by a migration.

All existing consumers, labels/accessibility, geometry and native input/consent/scientific policies
remain unchanged. This source batch requires independent original/post characterization and actual
public Qt/QML qualification; source preparation is not a runtime pass or whole-migration completion.


### B2: move the existing lazy message body, copy and reset procedures into their C++ owners

Prior art is AssistantMessage's readHumanDetails/refreshHumanDetails, fullHumanDescription/
humanActivityText/activityDescription, activity/user copy and resetDetails, together with both
AssistantMessage and AssistantPanel pool/reuse entrances. The existing AssistantViewModel owns
canonical first-id lookup, human-safe message_payload projection and version/scope revalidation;
ApplicationInfo owns display formatting, clipboard writes and the original row's UI operations.
The same assistant_message_presentation value helper owns literal line assembly and normalization.
No scientific/tool, account, disclosure-approval, Undo or model policy moves into presentation.

Keep the existing humanDetailsSnapshot property and its original lazy invalidation semantics.
It now carries one opaque, exact native HumanActivitySnapshot value containing only the original
human-safe projection, human-producer text, already-translated provenance and matched canonical
row identity (row_id/kind/status). It is not a new
store, canonical mirror or capability. Full-body formatting accepts only that metatype and never
recursively converts a frontend object graph. Expansion reads; collapse/reset clears. Payload
changes clear feedback, clear the snapshot, stop the original timer and refresh only when expanded;
status changes clear/refresh without changing feedback; text changes only clear feedback/stop the
timer. Identity/classification/pool/reuse resets close the original disclosure and deselect both
original editors. Actual child aliases replace frontend procedural access; their original Timer
and interval remain unchanged. No owner-change reset, window-retirement condition or publication
notification is added, and full-only canonical changes retain their original invalidation behavior.

AssistantViewModel::prepareActivityRead is the normal C++ ownership entrance behind the existing
public human and technical QML read getters, whose original invokable signatures remain as thin
C++ delegates for established non-row diagnostic/readback consumers. It retains their owner-thread, first-id/kind/status and original State,
generation/account/project/immutable-value guards. It adds no displayed-thread/hidden membership
restriction. Optional technical JSON remains explicit. Core copying preserves the original human
read followed by an optional second technical read, then the original compact-row identity checks,
one copyText write and feedback only for the same live row. Completed user copy remains literal,
including with no assistant owner, and never includes attachment bytes. The original explicit
copy catch is implemented through Qt's public pending-error API; other property/call boundaries
retain the established managed-value exception handling. Replaced private row/helper entrypoints
retire; the established public AVM read getter pair remains available. The original public
ApplicationInfo normalization/web/native-caption C++ bridges also remain byte-exact for existing
mechanism/diagnostic consumers, sharing the same underlying formatter and native-label owner.

Literal nonblank insertion, deduplication, order, UTF-16 normalization comparisons, native description
priority, human-text eligibility and outcome/error priority remain the prior implementation's.
Provenance stays translated at lazy capture time; this migration does not change locale freshness.
Same-version human/technical closure is a separately retained, unelected defect-fix delta; displayed
membership, new owner resets and publication/live-locale changes remain deferred. Source preparation
is not compiler/runtime/test qualification or completion of the broader procedural-QML migration.


The public read API delegates preserve the original human map fields, safe payload, eligible raw
JSON text type and provenance presence even when its captured translation is empty. The row's
full-human presentation still consumes only string text. All canonical lookup, serialization and
scope/version guards stay in prepareActivityRead; the human delegate rechecks that same prepared
value after map conversion, as the original read API did. Technical refusal remains an empty
string. Retaining these original C++ entrances adds no JavaScript compatibility algorithm, second
canonical owner, state or new policy, and leaves the core's original two-read copy timing intact.


The actual full-body formatter is the existing internal typed HumanActivityInput plus
humanDescriptionLines/fullHumanDescription/humanCopyText in assistant_message_presentation.hpp.
It is consumed by ApplicationInfo's migrated body/copy paths. An independent test-owned phase
adapter may include that same internal implementation to exercise its declared typed contract;
production adds no test-facing QML entrypoint, canonical injection or compatibility JavaScript.
Retaining the prior public C++ bridges preserves their original separate input-adaptation contracts
without restoring the procedural row functions or duplicating the pure value formatter.


The opaque HumanActivitySnapshot retains the original safe row_id/kind/status metadata alongside
its projected body data. prepareActivityRead captures these scalar strings from the actual matched
canonical row after the original equality guards; snapshotFrom carries those exact prepared values
into the existing lazy property. They are data, never a new permission/currentness proof, and are
not synthesized from a test fixture or the live delegate. The established human map getter uses
the same captured values, preserving its identical original envelope after the match. This adds
no public QML map/API, controller/store, lookup, refresh event, guard or copy-timing change. An
independent test-owned exact-metatype probe can observe the actual stored scalar identity through
the normal QVariant representation without a production compatibility or injection entrypoint.


### Opaque human-description conversion at the native display boundary

The first implementation is the existing lazy HumanActivitySnapshot publication and
ApplicationInfo full-description formatter above. The snapshot remains an opaque
registered native value with stored canonical identity; no public map or duplicate
canonical authority is introduced. The actual native display comparison reached
isVariant refusal despite a retained exact native snapshot at the row observation
boundary. A wrapper predicate is therefore insufficient admission for this call.

The formatter converts with QJSValue::RetainJSObjects and then requires the exact
HumanActivitySnapshot metatype. Generic JavaScript objects remain QJSValue carriers
rather than recursively enumerated maps or lists; they fail exact-type admission.
There is no structural fallback, QVariant coercion, serialization or getter-driven
reconstruction of a snapshot. Recognized Qt native wrappers use Qt's native-value
conversion. This is not a claim that every foreign native wrapper is free of its
own reference-load behavior. Snapshot provenance/identity, original engine/error
guards, compact prerequisites, literal formatting, lazy invalidation, currentness
and native Copy read timing remain unchanged.

The temporary boundary diagnostic is removed completely. The source correction
requires a freshly bound actual native comparison, all previously unreached body,
refresh, Copy/reset and unit suffixes, plus malformed/plain-carrier noninterference
coverage. Source review or a diagnostic run alone does not qualify this correction.


### Opaque snapshot metadata across compiled QML calls

The first owner remains the existing HumanActivitySnapshot publication and
ApplicationInfo description formatter. RetainJSObjects preserves nontraversal in
the formatter, but cannot recover a carrier already lost before native entry.
Actual generated AssistantMessage description code uses QVariant argument frames.
Pinned Qt6.11.2 coerces those frames before invoking the QJSValue signature; its
VariantObject path can fail to construct that argument, leaving undefined. The
actual formatter diagnostic observed null/undefined arguments, while a later row
observation retained the native type. That later state does not prove the timing
of a particular call.

Give the existing native snapshot an empty Q_GADGET metaobject. Qt can then carry
it as a value-type wrapper through the compiled QVariant-to-QJSValue coercion.
The header already participates in the existing QML module's automoc sources.
No Q_PROPERTY, QML element/value-type name, invokable, QObject, instance field,
store or global conversion callback is added. C++ fields and canonical identity
remain internal; exact metatype admission and RetainJSObjects remain unchanged.
This deliberately changes Qt value metadata, without exposing the payload.

The production source removes every temporary formatter diagnostic. Source
analysis identifies the conversion defect and supports this correction; actual
full display/refresh/copy/privacy and malformed-carrier qualification still must
compare the rebuilt application. Keep all original expectations and reached or
unreached suffixes; neither a bounded diagnostic nor passing direct unit calls
qualifies compiled real UI transport.


### composer draft handoff uses the stable ApplicationInfo UI actor

Prior art is AssistantComposer's session-selection/restore and Clear requested/committed signal
handlers, retirement reset and text/preedit/IME revision publication, together with the original
AVM sessionDraft getter/setter and session/history signal producers. The existing ApplicationInfo UI actor executes those
view procedures through stable dispatch with the actual composer/editor handles. Canonical
sessionDraft persistence and session/Clear signal producers remain in the existing AVM. QML retains
its original declared view data, controls and direct signal bindings; no new store/controller,
canonical draft, timer, registry, source-file read or consent/admission policy is introduced.

Keep the original sessionDraftIntent and clearDraft record shapes and plain object references.
Capture actual editor text/revision at the original event, clear a matching consumed record before
editor mutation, preserve changed successor text and active IME/preedit, and publish actual editor
text through the then-current original sessionDraft property. An unmatched restore still retires
its captured intent and preserves current text; an unmatched Clear commit keeps its record. A
failed Clear without commit never consumes the text. Retirement increments draftOwnerRevision,
then empties submittedDrafts and clears workReportDraft, without introducing extra resets. Only
text events publish sessionDraft; text/preedit/composition events retain their original revision
increment order and the QML int property's original numeric conversion.

The public managed Qt engine boundary belongs to the actual QML composer. Property/call throws
remain pending; no JavaScript function/evaluator or compatibility algorithm is introduced. Draft
record construction uses ordinary engine objects and restores the original object prototype before
publication. While constructing still-unpublished fields, own data properties bypass inherited
setters as the original object literal did. No field is normalized or given extra validation.
Weak QObject/engine survival prevents an operation from continuing through a destroyed control;
no new account/project/window eligibility is added.

This family does not complete the full inventory212 migration: consent/Share/Send ownership,
pending-ACK handling, work-report submission, chooser/model-effort state, selection/navigation and
all other recorded app families remain explicit subsequent work. Independent original-control
characterization must precede source application, then the same assertions must qualify the CPP
path; private source preparation is not a build/runtime/CI or complete-migration result.


The stable ApplicationInfo dispatch deliberately does not resolve composer.assistant or
panel.assistant before entering owner-independent, guarded or late-owner view operations.
This preserves original record/revision/reset/IME effects, popup-open and activated effects,
closed-prefetch coldness and owner-independent footer geometry up to the original later error
boundary. Current-view AVM lookup still occurs only at the original canonical publication,
refresh or selection point inside the unchanged native body. No nonnull guard, silent skip,
stale-owner capture, changed expectation, new policy/store/controller or compatibility JavaScript
is added. The previous private per-view-AVM dispatch candidates and their mechanical union remain
historical unelected source; disjoint hashes did not clear this semantic entrance class.


### saved-session browser view procedures use the stable ApplicationInfo UI actor

Prior art is AssistantPanel's session-button open/refresh sequence, sessionsTable prefetch and
its scroll/height triggers, activated/select row sequence and sessionButtons naturalButtonWidth
loop. The existing ApplicationInfo UI actor executes these view procedures through stable dispatch
with actual panel/popup/table/row/button-box handles. The existing AVM sessions/refresh/select/archive
owner retains canonical session operations and all original guards. QML retains direct dispatch and declaration;
no new controller/store, cached geometry, timer, pagination cursor or session policy is introduced.

Open the original popup before reading the actual current owner for the existing refresh call.
Prefetch retains opened, more, not-loading and contentY+height >= contentHeight-height checks in
that order, including the original two height reads; only then enter refreshSessions(true).
Activate the actual row first, then resolve the current panel owner, selection method and current
row ID in the original order. Native selection/archive/account/project/last-session safeguards
remain unchanged; direct existing archive/refresh and Qt accept/reject dispatch remain frontend.

Footer width reads the actual box count on every iteration, original itemAt/visible/implicitWidth
properties, and the final count/spacing/Math.max operation in original order. The managed public
Qt property/call boundary keeps the real QML binding's dependencies and pending thrown-value
semantics; it adds no JavaScript helper/function/evaluator. No width snapshot, per-row mirror,
notifier, clock or debounce replaces the existing binding. All original display strings, tr
contexts, native session name/modified labels, usage/account timer and locale behavior stay as
before; their actual count/visibility/font/translation/theme dependency behavior still requires
independent original/post qualification, not inference from source.

This family leaves usage/account formatting, notice/consent/tail/navigation procedures and the
other full inventory212 obligations explicit. It does not complete all procedural migration or
change provider/scientific/input/disclosure/Undo behavior. Private source preparation is not an
original-control characterization, build/runtime/CI result or source application election.


The stable ApplicationInfo dispatch deliberately does not resolve composer.assistant or
panel.assistant before entering owner-independent, guarded or late-owner view operations.
This preserves original record/revision/reset/IME effects, popup-open and activated effects,
closed-prefetch coldness and owner-independent footer geometry up to the original later error
boundary. Current-view AVM lookup still occurs only at the original canonical publication,
refresh or selection point inside the unchanged native body. No nonnull guard, silent skip,
stale-owner capture, changed expectation, new policy/store/controller or compatibility JavaScript
is added. The previous private per-view-AVM dispatch candidates and their mechanical union remain
historical unelected source; disjoint hashes did not clear this semantic entrance class.

## Selected-file presentation keeps its original published-model scan

FIRST AssistantViewModel::State owns selected_rows, file selection/admission and the selected_files
RowTableModel projection. Its refresh_file_presentation publishes canonical pending flags. Composer
only counts that already-published display model for pendingFileCount; it does not request another
native projection refresh or change file admission. The public RowTableModel::text method keeps its
original QVariant-to-QString conversion, followed by the strict literal string false comparison.

The existing stable ApplicationInfo entrance borrows the actual Composer, without eagerly consuming
its assistant/model in QML. Count and data changes each advance consentFileRevision before scanning;
component completion scans without a revision increment. Each numeric loop condition rereads actual
assistant, selectedFiles and count, and each text call separately rereads actual assistant/model and
uses its real method receiver, index and pending role. The local numeric count is published only when
the complete original scan succeeds. No snapshot, new canonical owner, cap, role filter, reset,
coalescing, account/currentness guard, content read, timer, cache or compatibility JavaScript is added.

Existing engine-backed managed reads/calls retain thrown values pending and the original earlier
revision survives a later failure; a partial scan does not publish its local count. The existing
Composer bridge's invocation-local control/thread/lifetime handling remains shared with draft edits.
Error reporting must retain the actual QML forwarding/binding boundary, rather than substitute a bare
native invocation or infer source positions/counts from output. Full same-dependency original/post
controls over real selected-file notifications, revision/order/reentry, display state, errors and
lifetime remain required before election. Broader accepted-input/admission/ACK/closure lifecycle and
all other procedural QML remain in scope; this finite presentation extraction does not qualify them.


### Desktop-only assistant availability and native toolbar dispatch

Prior art is ApplicationInfo's captured availability, the Main toolbar robot/pane toggle and the
AI assistance tab in AppPreferencesDialog. Browser builds now report unavailable unconditionally;
the navigator classification/probe is retired. Desktop availability remains true. The preferences
tab is disabled in browsers, while the robot remains clickable on every page and opens the ordinary
centered AppDialog explaining that AI assistance requires the desktop version. That branch returns
before reading the view assistant, requesting a pane, changing preferences or inspecting the device.

The complete existing desktop toolbar click procedure moves to the existing ApplicationInfo UI
actor. Its QML handler is one direct dispatch with actual controls/singletons, not eager assistant
snapshots. Keep the enabled check, show/hide admission calls, current Session reads, manual takeover
reset, focus-epoch/capture ordering and final manual-pane/preferences publication. No new backend controller,
store, cache, timer or permission authority is introduced. Existing file presentation, activity,
copy/disclosure/account/scientific/Undo behavior remains additive. This source change implements the
platform requirement; actual desktop/browser builds, UI/runtime and remaining full checks follow.


### Native usage and account presentation

Prior art is AssistantPanel's JSON projection, maximum/allowance scans, labels, account plan/initial,
plan-word map, allowance descriptor filter, reset clock and account-disconnect close branch. The
existing AssistantViewModel remains canonical usage/account owner. ApplicationInfo now executes the
view procedures; QML retains bindings, layout, its existing Timer and a one-call allowanceWindow
forwarder used by the actual filter callback. No second data store, controller, timer or refresh/
identity/admission policy is introduced. Translations retain AssistantPanel context and the original
branch/read ordering, with existing native translation-binding capture.

Script values retain identity in the same engine. Desktop code uses the declared Qt QML private
interface for rooted VM values, default-hint addition, relational comparison and intrinsic for-of
acquisition/next/close. Nested unwind closes inner then outer on body failure; iterator protocol
failure skips that iterator's close and propagates through an active outer body. Named/member calls
retain primitive accessor receivers and the pinned VM's late getter/call order. Pending exceptions
remain pending except the original JSON projection catch. Interruption completion is local to the
synchronous operation frame, never persisted application state. There is no evaluated JavaScript
shim or mutable-global Symbol/Reflect shortcut.

The shared named and member call entrances check engine readiness immediately after their
original callee lookup, before invocation, callable classification or non-callable error formatting.
This extends the FIRST guarded deferred-member and spread-call entrances to both direct call
paths. Qt's object `toQStringNoThrow` may consume an already-pending exception while making an
error description; it must not replace the original getter failure. The check preserves every
thrown value, including false, undefined and ordinary objects, without another getter, catch,
conversion, value-type test or special case. Original no-exception non-callable descriptions,
receiver/argument order and the JSON projection's explicit catch remain unchanged. Interruption
uses the same existing synchronous-frame readiness latch; no controller or retention changes.

A direct member call on a null or undefined receiver uses Qt's `CallProperty` description,
“Cannot call method”, while read-only property access keeps “Cannot read property”. Only that
direct call description changes; callee lookup, arguments and the first-error guard above remain
unchanged. This does not copy Qt's error-formatting behavior over an earlier getter failure.

Actual Array.from, split/map/filter, casing/slice/join, Date, Math and String.arg calls are retained.
Map/filter consume native callable values holding the original QML context; the filter's Panel is
held with Qt's guarded-pointer mechanism, so retaining a callback does not retain the widget or a
C++ stack frame. Its existing allowanceWindow forwarder preserves the actual method call and scope.
Primitive string indexes use the VM numeric operation: pinned primitive Array.from still uses UTF16
indexed fallback, while for-of uses its actual string iterator. Uppercase expansions are not cut.
The history attachment reader's prior primitive-string numeric index uses the existing numeric
bridge only for primitive strings; object/array-like reads and all original metadata/limit/reference
rules remain unchanged.

Qt6::QmlPrivate is a normal explicit desktop dependency. Browser availability is already disabled;
its public presentation invokables supply valid empty/unavailable bindings without Qt private WASM
headers or backend queries. This does not remove other browser file, transport or rendering code.
The source migration is implemented before full verification; desktop/WASM builds, actual UI,
callback/reentry/lifetime, locale/clock and final app/native/scientific/platform/CI checks still follow.


### Native acknowledgement and window focus dispatch

The existing Composer acknowledgement transaction and Main assistant focus procedures execute in ApplicationInfo, extending the earlier draft, selected-file and usage moves. Composer still owns submittedDrafts, revisions and editor state; AssistantViewModel and its message table remain the admission and history authorities. Native iteration uses the current engine's intrinsic iterator protocol, including custom iterators and abrupt-completion closure. Bookkeeping is published before editor clearing, with the original successor, revision and IME checks and repeated current-owner reads.

Main retains its named one-call forwarding functions so existing callers and Qt.callLater coalescing keep their function identities. The two original deferred arrows become distinct native function values per invocation, retaining only their original lexical values and QML creation context; Qt's existing delayed-call queue still owns scheduling. No additional window-retirement guard, timer, controller or state store is introduced. Focus ancestry, geometry dependency reads, opener fallback and original effect order stay in the native procedure.

The shared script bridge resolves unqualified names through the original QML scope, context properties, imports and global fallback, preserving dependency capture and call bases. Native map/filter callbacks retain their creation scope. Panel presentation functions keep thin forwarding methods where their original function scope is observable. Null member reads use the original property-read error wording. Browser builds keep the assistant unavailable and do not acquire a private Qt dependency. Desktop/private-Qt compilation, complete runtime and malformed/reentrant carrier checks remain required after the migration.


### Native consent and admission procedures

ApplicationInfo executes the original Composer capture/ownership/submission, Panel consent-send and ConnectionDialog offer/acceptance procedures. This extends the earlier draft and acknowledgement moves; AssistantViewModel remains the sole backend disclosure and admission authority. Existing records remain in their original view properties. Thin QML forwarding functions retain the original creation scopes and callable identities. Current-owner, revision, IME, file, account, model, project and context checks execute in their original order, including repeated reads around synchronous callbacks. Waiting retains the existing record; retirement and uncertain/native results keep their original handling.

The existing native callback type retains the accepted offer's original lexical references and QML context through marked VM member storage. The offer's currentDraft callback and accepted-offer current callback remain real function values; no evaluated JavaScript, mutable-global iterator substitute, extra store, controller or admission policy is added. The original explicit disclosure/projection catches remain the only places that consume script exceptions. Native and browser compilation and the complete post-migration runtime and reentrancy checks remain required.


### Native common project transactions

Main and AppState retain declarative view state and thin named dispatch methods. ApplicationInfo executes their Save, Save As, picker, unsaved-question, deferred close/reset, native Create and session-project continuation procedures. Session remains the existing project owner and performs every actual save, open, discard and creation. The original action values, abandoned callbacks, intent identities and notification/effect ordering remain in the original view fields; no transaction store or controller is added. This brings the ordinary and assistant-originated paths to the same native dispatch design.

Common stateless VM operations and native callback storage compile on desktop and browser builds through the declared Qt6::QmlPrivate dependency. Both pinned WebAssembly kits ship that normal target and its private headers. Assistant-only public methods retain unavailable browser definitions, including an error-shaped disclosure object, without querying the assistant backend. Non-capturing delayed project actions use the VM's QML-scope function representation so Qt's existing delayed-call queue owns its original QObject guard; captured continuations retain distinct function identities and original lexical values. No JavaScript source is evaluated.

Truth testing throughout the migrated usage, focus, consent and common transaction procedures uses the VM's raw Boolean operation, including directly stored QString values. It does not pass through public managed conversions that can consume an already-pending exception. Explicit original projection/disclosure catches remain explicit; admission and property errors remain pending. The previous consent browser-definition omission is corrected for the whole declared family. Full desktop/browser compilation, error attribution and complete runtime/reentry verification remain required after migration.


### Native editor lifecycle and commit completion

ParameterField is the first parameter editor; ParameterCell and TextCell share its draft ownership and reentry design. ApplicationInfo now executes their procedural focus, draft capture, assistant edit/allow/cancel, Escape, commit and lifetime transitions. The existing view fields and declarative clean-text bindings retain their ownership; IME, owner/project/item identity and original in-progress tokens still determine each transition. Parameter writes still use ParameterItem.value/free, and text cells still emit the original committed signal to their model owner. No scientific calculation, validation policy or Undo route is replaced. The descriptors distinguish the original field/cell lock and item rules rather than imposing a new common restriction.

Commit's original finally cleanup is native too: a pending script exception is suspended with its exact value and stack trace while the original latch-release predicate runs, then restored unless cleanup throws its replacement. This is completion transport, not a new catch/refusal policy. Original typed refusals retain each component's translation context. ParameterCell sizing/refit and shared TypedInput validation execute through the existing engine and formatting providers. Native/browser compilation and full input, reentrant publication, destruction, successor-draft and error checks remain required after migration.


### Native remaining form and picker dispatch

ValueField and SelectorField now execute commit, refusal, lifetime/current-owner and selection sequencing in ApplicationInfo, following the earlier parameter/text editors. Their original compiled Qt.binding restoration stays as an inline declarative callback at the final native-controlled step. Structure and experiment file pickers retain their actual request/project/experiment records and original cancellation/admission order; scientific loads still go through the existing ProjectViewModel. Physical experiment-input gestures retain their one-use proof, press identity and consume-before-action order through the existing AssistantViewModel APIs. No input authority, new store/controller, backend guard or Undo policy is added.

This migration preserves the current structure picker's actual property accesses, including its previously undeclared webRequestProject and loadDialog.intent references; those pre-existing defects require separate identification in the full checks rather than a silent ownership-policy change. Native/browser builds and full physical-input, picker-reentry and error checks remain pending.


### Native remaining Composer input and work-report procedures

ApplicationInfo executes Composer's remaining work-report capture/completion, file chooser admission/cancellation/retirement, focus/selection and owner-reset procedures. Existing AssistantViewModel receipts and file-selection tokens remain authoritative; records remain in their original Composer/dialog fields. Successor revision, IME, owner, binding and scope checks keep their original order. Selection is consumed before callbacks, and file answers still reach their original owner or its cancellation route. The remaining model/effort popup and Panel presentation procedures are separate migration work; this section does not claim their completion.


### Native assistant choices, notices and conversation presentation

ApplicationInfo executes the remaining model/effort choice construction, sorting/selection, reconciliation, keyboard navigation and deferred focus/scroll procedures. AssistantViewModel remains the actual model/effort authority; the popup's original intent/current-owner and available-model checks keep their original order, and selection presentation follows the actual setters, including refusal/no-op. Delayed row focus retains its original lexical values and checks, with no extra window/retirement guard. Original named forwarding functions retain their callable identities.

Panel notice capture/anchor projection, session restoration, report links, file drops, focus and conversation user navigation, admission observation, notice reveal and tail following now execute in the same existing native UI owner. The original view fields, message table, one-use file-selection receipts and clipboard/report owners remain authoritative. URL regular-expression literals are created by the pinned VM and invoke its actual test method; there is no replacement URL policy or native-regex approximation. Message table-tone and sent-file presentation retain original translation, font and array iteration dependencies. Intrinsic iterator/error handling and native callback arity/scope/identity follow the preceding moves. No controller, message cache or script shim is introduced.

Native/browser compilation and complete actual input, model-change/reentry, history geometry, privacy, link and error verification remain required. Remaining general controls/preferences actions and chart, scene and report procedures are separate source work; this section does not mark the full migration complete.


### Native preference actions and skill-source selection completion

ApplicationInfo executes the existing preference dialog's diagnostics-copy procedure, assistant-change reset, skill-source press/click records, folder/web selection opening and retirement, choice actions and engine-thread list construction. The first implementations are AppPreferencesDialog's assistant diagnostics and skill-source controls, with the existing AssistantViewModel selection IDs, revisions and cancel/add methods remaining authoritative. No selection record, source collection or preference store is duplicated. The source-row gesture and dialog selection records stay on their original views.

Native dispatch preserves original reads, guards, repeated field access, literal fields, cancellation/reentry order and explicit copy catch. Only that original catch discards a pending exception; recovery checks and writes may still throw. Currentness is checked at the original points before/after report creation and clipboard publication. Script arrays, context names, coercions and callbacks continue through the current VM; preference writes still use the original setters. Translations keep the dialog context and extraction markers. The browser keeps all invokable definitions, with its assistant UI unavailable; ordinary preferences remain active. Full compilation and runtime verification follow the complete source migration.


### Linkable native script bridge storage and context lists

The first native presentation bridge retains callback values in the current VM's garbage-collected heap. Qt 6.11.2 does not export MemberData::allocate or its vtable. The bridge therefore uses the exported ExecutionEngine::newArrayObject(values, length) allocator for that same private retained-value vector. Input values are rooted on the VM stack during allocation; the callback's traced ArrayObject pointer roots the vector afterward. Direct ArrayData reads and write-barrier writes preserve references, update ordering and exception state without consulting global Array, prototype properties or user script. The array is never exposed to script. Empty captures do not require array data access.

The same pinned Qt implementation is prior art for live QQmlContext QObject-list wrappers. Native context lookup distinguishes absent names, IDs and selected external slots. IDs retain their own original capture/read path, independent of public property storage. For an external slot, the bridge uses only the existing public context, weakly guards its identity, and checks its current index before and after the original property capture and QVariant copy. It never recreates empty public storage from retained context metadata. A known name whose original public storage is absent, replaced or out of range returns undefined with the name still found: it does not expose a later global, keep an earlier value, invent a new invalid-context error or clear an already-pending script exception. This is an explicit safety definition for retired storage, not a claim that upstream unchecked reads had defined behavior there. Valid aliases, explicit undefined shadowing, imports, QObject notifications, method receivers and original capture ordering remain.

Local count/at callbacks continue to read the current exact QList<QObject*> value; they do not snapshot it. One lifetime entry per active context/slot/engine holds only weak owner/engine identities, retained context metadata, the slot index and weak VM wrapper handles. Each new read prunes expired handles. A non-reused numeric token travels in the list's native data field, so old aliases cannot bind an unrelated new QObject at the same address. Count/at resolve that token before touching any raw QObject, verify the current public storage/index/type, and check each requested element against the current list size. Retired owner/engine/slot/type yields count zero or null at; a live alias observes replacement and shrink. No forever registry, list-value cache or second model is created.

Owner/engine destruction removes the entry before any reentrant cleanup and clears the raw property.object field on its still-live wrappers. This preserves valid native list-reference object identity while making normal QVariant conversion and typed list-reference conversion of directly bridge-created wrappers safe after retirement. Native list-reference copies keep their own existing Qt weak owner and the numeric token, never a pointer into GC-owned bookkeeping. The ordinary exported QmlListWrapper factory/type/prototype remains. Qt's existing GC critical section covers only raw-owner factory construction and weak-handle registration, with the result rooted before collection resumes; it does not disable ordinary collection or depend on mutable script globals. Ownership metadata is confined to the original QML context/engine thread and removed on either QObject's destruction. Its dedicated lifetime connections do not replace original property-capture notifications.

This repair owns the Edi native context resolver, its default QVariant conversions and directly bridge-created wrappers. It does not claim to repair every Qt typed export/reimport: public qjsvalue_cast<QQmlListReference> followed by toScriptValue can create a generic Qt wrapper outside this bridge, and a later typed conversion after owner death still reaches Qt's unchecked raw property.object path. Edi currently has no QQmlListReference/fromScriptValue consumer or external context-list producer; its existing typed QML lists are declared model/property lists or native-array projections, not this export/reimport route. The retained source-bound census/escape guard must reopen this design and its gates for a new typed-reference consumer, context-list producer or typed-list conversion route. No vendor patch, global Qt interception or new engine framework is authorized by this repair. This concrete public Qt limitation remains explicit rather than being described as universal lifetime safety.

ProxyObject, ProxyFunctionObject and ProxyConstructorObject all declare Managed::Type_ProxyObject; native member lookup uses that discriminator instead of taking the hidden ProxyObject vtable address. Generic object lookup, proxy dispatch, receiver identity, reentry and error handling retain their existing paths. No Qt implementation symbols are redefined, access restrictions bypassed or missing cases stubbed.

Primary reference: qt/qtdeclarative v6.11.2 src/qml/jsruntime/qv4memberdata.cpp and qv4engine.cpp, src/qml/qml/qqmlcontext.cpp, and installed qv4proxy_p.h/qv4arraydata_p.h declarations. Normal native/browser linking and callback, context-list, proxy and reentry runtime verification remain required.


### Receiver-aware lookup uses the current VM's virtual getter

The first native member bridge is `panelUsageGet`, shared by direct reads, ordinary and deferred
member calls, and chart spread calls. Its QObject branch keeps the captured QML context, import
handling and method-attachment flags. Other objects now use Qt's receiver-aware `Object::get`
instead of reproducing an internal-class/prototype lookup. Inherited `resolveLookupGetter` does
not imply inherited `virtualGet`: QML lists, sequences and variant associations have their own
getters. An ordinary object can also have an exotic prototype, including a proxy. Qt's
`Object::internalGet` stops at that boundary and invokes the prototype's virtual getter; a raw
`resolveProtoGetter` walk does not. Neither a direct-proxy exclusion nor checking only the
receiver's lookup resolver closes that class.

Named primitive reads use the same virtual prototype lookup with the original primitive as the
receiver. String length retains its UTF-16 special case; a string's own numeric property is read
from its boxed view before its prototype. Existing numeric subscript operations remain separate.
No user getter is read to choose a fast path, no graph is enumerated, and no mutable global
helper or JavaScript shim is consulted. The native getter owns reference refresh, proxy traps,
accessor receiver identity and pending exceptions. This fixes a source-proven dispatch defect;
it does not by itself establish the cause of any particular sidebar or table failure.

Primary prior art: Qt 6.11.2 `qv4object.cpp` `Object::internalGet`/`virtualGet`,
`qv4object_p.h` receiver-aware `get`, `qqmllistwrapper.cpp` `virtualGet`,
`qv4sequenceobject.cpp` `Sequence::virtualGet`, `qv4variantassociationobject.cpp`
`VariantAssociationObject::virtualGet`, and `qv4lookup.cpp` primitive accessor lookup.


### Private QObject member lookup requires an identifier key

The first native member and QML context bridges construct their names with `ExecutionEngine::newString`.
Qt 6.11.2 distinguishes that allocation from `newIdentifier`: the latter also calls `toPropertyKey`.
Ordinary `Object::get(name)` performs that conversion before virtual dispatch, but the bridge's direct
`QObjectWrapper::getQmlProperty` call bypasses it. The private getter's missing-member fallback uses
`name->propertyKey()`, whose precondition is an already valid identifier. Both bridge entry points now
establish that precondition before any private context or QObject lookup. This is internal key
normalization, with no user conversion, property read or enumeration.

Passing an invalid key is not a missing-property query. In the pinned implementation, the hash's
empty slot has an invalid key and index zero; querying it with an invalid key can select that unrelated
index rather than report absence. This explains why absent QObject members can incorrectly produce
`ObjectCtor`, including a child without `children` and a sidebar child without `gradient`. The ordinary
missing-member result must remain `undefined`; the sidebar fade selector and focus recursion keep their
original predicates and callbacks. Context/import/method flags, receiver identity, getter count,
exception propagation, virtual-dispatch repair and destruction-only stored reads remain unchanged.

Primary prior art: Qt 6.11.2 `qv4engine.cpp` `newString`/`newIdentifier`, installed
`qv4string_p.h` `propertyKey`/`toPropertyKey`, `qv4object_p.h` `get(StringOrSymbol*)`,
`qv4qobjectwrapper.cpp` `getQmlProperty`, and `qv4internalclass.cpp`/`qv4internalclass_p.h`
`PropertyHashData`/`lookup`. Actual sidebar and full UI/runtime verification remain required.


### Deferred table work belongs to its actual QObject

The first table implementation is DataTable's `columnFitLife` scheduling token and TableRow's
cell-width/children signal callbacks. The token is a retained script object; its `alive` field
does not prove that the table QObject or its QML context still exists. A callback that only
checks that field can later resolve a null `table` id. The row signal callbacks had the same
missing boundary: their retained table wrapper can outlive its QObject, then a signal from
remaining cells reads `fitColumns` on that retired wrapper. This is a common lifecycle defect
also observed before the procedure migration, not a reason to suppress delayed warnings.

Queued fit callbacks now retain their actual table alongside the existing token. Before
reading the token or any table/context member, the callback inspects that retained native
QObject wrapper and its captured QML scope owner with QPointer and QQmlData, refusing a
deleted or deletion-queued owner or an invalidated QQmlContextData. These are native state
checks, with no context-name lookup. It rechecks both owners after token reads and queued-state
publication, then invokes that same retained table rather than looking up an id in a retired scope. This bookkeeping does not
retain the QObject or introduce a replacement table/model authority.

Both row signal callback forms retain the same token and apply the same owner check before
member/context access and after `applyWidths`, which may reenter teardown. The existing
`Qt.callLater(table.fitColumns)` method remains the queued row action; its identity and Qt's
per-function coalescing are retained. Qt 6.11.2's delayed queue itself guards QObject methods
and JavaScript functions with an immediate QML scope against deleted/deletion-queued owners.
The native closure scheduled by DataTable is not one of those automatically guarded function
representations, so it must perform its own explicit captured-owner check.

The destruction-only stored-property reads, connection disabling, row detachment, virtual
member dispatch and identifier normalization repairs remain intact. Live fitting, width
assignment, pending exceptions and reentry keep their existing operations. The owner-file
strict warning gate and normal UI/teardown suites must verify the repair; no warning budget
or numerical expectation is changed. Primary prior art: Qt 6.11.2
`src/qml/qml/qqmldelayedcallqueue.cpp` `addUniquelyAndExecuteLater`/`execute`, and the installed
`qv4qobjectwrapper_p.h`/`qv4qmlcontext_p.h`/`qqmldata_p.h`/`qqmlcontextdata_p.h`
native wrapper, guarded scope, deletion-state and context-validity interfaces.

## Pending connection caption uses the actual connection owner

FIRST AssistantViewModel already exposes the authoritative connecting state and
its localized connectionLabel. The signed-out panel remains visible while a real
connection is being prepared, since connected stays false until the existing
native ready/authentication conditions hold. Its central prompt now shows that
existing pending label while state is connecting, rather than incorrectly saying
No ChatGPT connection during that operation. Every other disconnected state
retains the original translated No ChatGPT connection prompt.

This is a declarative caption projection, not authentication or selected-file
approval. Connected/readiness, outgoing-data admission, consent, account identity,
errors/notices, cancellation and actual process/transport settlement remain their
existing backend owners. No timer, retained account, synthetic connected flag,
new state or hidden error is introduced. A pending attempt, successful readiness,
refusal/error/cancel and genuine disconnected state must retain their actual
visible meanings under normal independent UI verification.

## Conversation display and transport readiness are separate projections

FIRST ViewedSession already retains a verified conversation independently of its
disposable execution process. The existing account projection likewise retains
that verified account during an approved same-session resume. After Share installs
new skill instructions, generic_prepare_thread retires only that settled process
and resumes the same thread. Connected correctly remains false until the original
native authentication/ready proof completes; replacing the whole chat with a
connection prompt during this owned transfer misrepresents the retained view.

AssistantViewModel.conversationAvailable exposes display availability separately:
an actually connected conversation, or the still-current ViewedSession paired
with its exact approved ResumeCheckpoint. The latter checks thread/email,
project/model/controller, generation, account epoch, history owner, workspace and
structurally identical approved disclosure. The getter reads existing immutable
identities only. It never calls current_disclosure, resume_identity_current,
staged-skill/file checks, provider operations or model mutation. Its dedicated
notification uses the existing per-property observed/version publication owner.
No history-nonempty test, presentation latch or new retained account is added.

The transcript/composer pane uses this display property and the signed-out overlay
its inverse. Every connected/send/drop/model/auth/approval guard remains unchanged;
retained display does not grant input or claim a ready connection. The existing
header continues to show the real connection/cancel state. Conversation error
notices and the original Stop/cancel actions remain visible through their normal
channels. A local same-approved-scope preparation failure may retain the verified
chat with its actual error and honest Connect retry header; it is not an account
failure and does not require destroying the retained view. Real transport failure
clears the resuming owner, and sign-out, account/project retirement, Clear, archive
or different-thread selection invalidate their original owners. Cold login,
unknown/different account or stale scope cannot use retained rows as display
proof. Browser/unmanaged paths keep the original connected-only availability.


### Scientific stage acceptance is distinct from flag setup

FIRST is the existing shared delegated refinement developerInstructions in
AssistantViewModel::State::generic_start_thread, refinement-strategy's implicated
group/accepted-work loop, assistant_native_tools run_fit/set_free descriptions,
and widget_free_group_range/matches plus the ordinary ParameterFilterModel Free
menu. These owners already distinguish one new unvalidated group from retained
accepted work and route an exact whole eligible uniform category through its
original bulk control. No alternate stage controller or optimizer is introduced.

The guidance now makes acceptance explicit at the existing run_fit boundary:
reconcile the complete actual free population before fitting. Native eligibility,
default free flags, earlier setup and a successful edit do not scientifically
accept a group. A single batch or several edits before the first fit do not merge
distinct new categories into one assessment. New background and profile blocks,
and new coordinates and ADPs, are introduced separately; other unvalidated
categories stay fixed until the current assessment. Earlier accepted useful
eligible groups remain cumulative. A failed new block is diagnosed/repaired
without discarding accepted stages or adding unrelated categories. Explicit user
combined groups/subsets/order and native automatic-background ownership retain
priority. Evidence-justified within-profile groups and simultaneous X/Y remain
available; there is no universal category order, fixed stage count or all-free
background requirement.

This is app-owned delivered guidance, not a native scientific-acceptance detector
or hard free-category veto. Normal native edits still preserve explicit arrays,
atomic/partial receipts, native eligibility and original Undo/currentness. The
bulk matcher is unchanged: exact current displayed eligible membership plus one
uniform flag admits the original Free/Fixed menu; subsets and explicit order keep
their ordinary paths. The existing summary-first/windowed inspection, unchanged
fact reuse, own offered syntax before unnecessary web lookup and failed-fit Undo
rules are retained; no raw-data quota, omitted-view reinterpretation or syntax
search proxy is added. refinement-strategy carries its new body version/hash in
the existing index, with other skills/capabilities/references unchanged.

A supplied bounded real-provider observation introduced several new unvalidated
blocks before one assessment despite the prior guidance. This motivates the
clarification; source wording cannot prove future adherence, optimal scientific
judgment or a successful provider/mode matrix. Actual delivered requests,
assessment order, accepted-stage retention, bulk-control use and compact evidence
choices still need independent observation. No hidden transcript/oracle was read
and no provider/model response is treated as a backend guarantee.

## Typed assistant values

The panel reads the pending question and plan, the account, a draft's admission and a manual press's proof as typed values (ADR-0015 §2), and an empty `question_id` or `plan_id` now means there is none, where an empty map did before.

## Repeated reads show as one step

Consecutive successful reads with the same tool (`inspect_data`, `inspect_project`, `list_parameters`, `diagnostics`) show as one step in the conversation: the first read's row, its caption counting the reads ("Inspect diffraction data (4 times)") and its details listing what each read, such as the rows and dataset of a data read. Only the display folds; history, copies of the step and work reports keep every call. A failed, refused or still-running read stands alone, and so does any step that changes the project.

## Finished steps fold into one line

Two or more finished steps in a row show as one line with one icon (a check, or the failure's when a step failed) and their number ("5 steps"); steps that fold
reads count as one. A click on the line shows the steps under it as rows of their own, and a click on a step shows its
details; another click on the line folds them again. A step that is pending, failed, refused, partial or unconfirmed, a
question, a plan and an answered request are never folded: they stay in their place and end the line. The steps fold as
they finish, so during a turn the line grows and the running step stays below it. Which lines are open is kept in the
message model by the line's first step, because the list reuses its rows. A step's number does not change with folding.
Only the display folds; history, copies and work reports keep every step.

## Working status while actions are shown

The status bar keeps its existing working label and rotating icon visible during
a turn when Show actions is selected, including when the chat panel is visible.
The loader follows working/presentation state directly; reading its child’s
effective visibility would keep both hidden after an idle turn. The same
assistant state ends both the text and animation. Normal chat mode keeps
its existing panel-dependent presentation.

## Runtime process lifetime

CodexAgent starts the official runtime through a bundled native guard, installed
beside the app. The guard forwards the existing stdio protocol and watches the
owning app process independently of stdin EOF. On POSIX it owns a separate session
and stops its process group on parent death or termination. On Windows it assigns
the suspended runtime to a kill-on-close job before resuming it; its parent watch
holds a process handle. The job handle is not inherited.

Input forwarding is bounded and output remains the runtime's original bytes.
The helper has no account, model or scientific authority. Missing guard binaries
refuse startup. Explicit development-runtime compositions may locate the guard in
the configured app build directory, so standalone observers use the same helper.
Tests use a recorded initialize response and a runtime with child
and grandchild processes that ignore EOF, then kill the native host or retire the
agent. Platform execution is still required on each supported build kit.


## Account button icon

The connected account button uses the existing person glyph instead of an initial
derived from email. Its accessible label is ChatGPT account. The original account
popup still presents the verified email and plan; no full name is inferred.

## Session-browser title width

The Session column uses the table's existing spread-column rule so its text can
use the remaining row width. The default filler rule reserves that spare width
as padding after the fitted text, which caused premature title elision in this
browser. Row numbers, modification dates and archive buttons retain their columns.
Titles elide only when their available space is exhausted. The browser layout
regression covers a readable ordinary title, resizing and an overlong title.

## Copied and attached work report

The work report that Copy work report copies, and that Help and feedback sends with its Attach AI work report box
(edi ADR-0063), is compact JSON without what a reader does not use (owner, 2026-11-19). Each tool reply appears once,
as the text the model read (`row.payload.contentItems`). Its native duplicate (`nativeOutcome`) and the projected copy
in the work evidence are replaced by a short note naming that field. The skill texts become their byte count beside
their existing id, version and SHA-256, and the tool schema becomes the tool names, its size and SHA-256. The report
retained in the project and its history are unchanged. Applied to the owner's 2026.11.22 report, the same rules take it
from 7.4 MB to 1.9 MB.

What stopped a connection before any work began, such as settings the runtime sent that edi could not read, stays in the
report of the work that follows the new connection: its method, stage and class. A sign-out, a Clear and another project
start a report without it.

## Limits of a shown step

With Show actions on, a step whose own control has not answered for 10 s (its page, group, popup, place and value stay as
they are) is done without showing it, and the next step is shown again (the owner, 2026-11-24). A fit is the exception: it
is always a click on Fit, so one whose button cannot be clicked is refused (2026-12-20). A step is one item of a
call, such as a parameter, an alias, a create, Save or Report. It also has 45 s in all, as a
backstop: an item of several clicks normally takes 20 to 25 s, so the backstop does not end a step that is moving. A
calculation, a load or a fit does not count against either. Nor does the time a fit shown step by step waits for the
user to close a dialog, to finish typing or to come back from another application: the one clock behind these limits
(`ShownClock`) stands still for as long as that lasts, told by its begin and its end. After such a break the step has its
whole time and all its tries again, since nothing could be tried during it, and a press held when the break came is taken
back and made anew, also when the dialog closed before its release. Only a close of the window that happens ends the fit;
one the user answers with Cancel does not touch it. One look adds at most 1 s to the 10 s, so a window that was at
work does not count as a control that did not answer.

A text field of a form is typed into character by character, for a few milliseconds at a time, so the window goes on
answering and these limits hold while a long text is typed: one that takes longer than the 45 s, such as a very long
project description, is entered without showing it. A user who closes the shown Create project window, by a press
outside, Esc or any other way, cancels the request: no project is created and the reply says so.

A shown press waits until a popup that takes the focus, such as the assistant's panel or a list with a search field, has
finished opening or closing. The focus moves only then, and a button that loses the focus while it is pressed does not click.

While files of a linked scan are still to be downloaded, its fit starts directly, without shown clicks.

A shown step that fails by an error in its own code says that error's reason in the result's `message`; only a failure with
no reason of its own says that the outcome could not be confirmed.

When the shown actions end, with the turn or at a question, the shown pointer leaves the window, so the last control it
used does not stay hovered; a pointer the user moved since is left alone.

## Closing the open project

The assistant closes a project in two ways: `create_project`, and a conversation chosen in Sessions whose own project is
another one. Both go through the window's question about unsaved changes (edi ADR-0052).

For `create_project` the user's choice of a new project is the consent, and no second answer is asked for (the owner,
2026-12-14, replacing the rule of 2026-11-25 that only the user answers). It is the same with Show actions on and off:

- The assistant answers the question itself. The open project is saved in its own folder or `.zip` and closed; one with
  nothing unsaved is closed.
- The answer to the model names the project that was closed, and says whether it was saved, so the chat can name it.
- When the save fails, or a project with changes was never saved, it stays open, nothing is created, and the model reads
  why, so it can ask the user.

**The project of a conversation** is the one it was held with: the one open when it began or at the user's last message, or
one the assistant made in it. Save as takes it along. What is opened, created or reset afterwards does not change it, and
a conversation that is only shown beside a project does not take that project. Chosen in Sessions, it offers its own
project. After a Reset it goes on without one, and the next start does not open the project that the Reset closed.

A conversation chosen in Sessions closes a project that is not empty only on the user's answer:

- With unsaved changes the buttons are Save, Discard and Cancel. With nothing unsaved they are Close project and Cancel.
- Cancel closes nothing.

For both:

- A project without structures, experiments, relations, scan settings or results, and without unsaved changes, is
  replaced without a question.
- While a tutorial runs, or holds the user's project aside, both are refused with that reason, and the tutorial goes on.

No other tool closes a project: the undo tool undoes a fit in the open project, the loads add to it, Save writes it.

## A conversation left before it is saved

New session and opening another conversation leave the shown one at once, while its last save may still be running or may
have failed. The app keeps such a conversation in memory until edi closes. When its save fails, the assistant's error
line says so, with the reason. A failure of the open conversation's own save stands before it, and two or more left
conversations are counted. Opening a conversation again tries its save once more, and the line goes when all are on disk.
