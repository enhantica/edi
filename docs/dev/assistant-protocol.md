# Assistant integration protocol

The public interface is `core/include/edi/assistant.hpp`; provider-specific Qt transport lives under `assistant/native/`. The controller is owner-thread only. Its borrowed Project and Worker must outlive attachment and pending deliveries. Host hooks forward public events, dispatch transport asynchronously and apply the closed typed Edit through the existing editor. `attach`, external `notify_changed`, cancellation and connection changes revoke stale authority.

Commands and events use strict JSON with schema `edi.assistant/1`; revisions are decimal strings. Provider calls bind connection, turn, request, project, revision and call ID. User approval has a separate trusted entry point. A call ID is idempotent only for the exact same complete invocation. Partial stream arguments never execute. Errors have `edi.assistant.*` codes; interrupted lifecycle events and malformed bound tool calls remain distinct. Batch edits validate the entire typed model domain and complete dependent relations on a copy before invoking the host edit door.

`OpenAiStream::feed` accepts fragmented SSE bytes; `finish` requires a completed terminal event. EOF, malformed UTF-8/JSON, duplicate fields, nonfinite numbers and bounded-size overflow refuse. The native adapter supplies request authority, never model-generated fields. A native response terminal is delivered only after the HTTP request finishes successfully, so tool follow-ups cannot collide with the previous request.

Independent probes include the real public header and link `edi::core`. The tests lane owns `assistant_contract_probe`; production provides no test JSON-lines executable. Build through the normal `app-build` environment, optionally selecting that target via `EDI_APP_TARGETS`. A locally supplied compatible `CRYSTA_SDK_DIR` is diagnostic only and does not replace release/CI SDK proof.

Current slice: parameter inspection, diagnostics, explicit plan approval, typed parameter/free edits, isolated single/joint real FitJob trials and checked result adoption. Scan artifact transactions, complete baseline-objective establishment, product skill resources, attachment transfer, native Claude, browser companion/hosted delivery and native project conversion remain owed. A missing recorded comparable baseline prevents automatic adoption rather than inventing an improvement.


The app environment declares two genuine local Pixi source dependencies. The runtime recipe
wraps the exact official 0.172.0 standalone app-server archive, with the exec-server and platform helpers, and
original notices. The math source recipe installs only the pinned Common/MathText/XITS closure;
the original app compiler and Qt kit still compile those subtargets. Pixi installs/reuses packages
before tasks execute. No assistant provision task or task dependency hook remains. Recipe SHA256
pins, the compatible backend pin and the generated per-platform `pixi.lock` own acquisition.
CMake reads installed namespaced receipts and stages immutable application runtime copies only
inside its own build tree. It never writes into the Pixi dependency prefix. The installed Edi/QtIFW
bundle carries native bytes/fonts/notices, with no Python/Pixi build runtime.

Official assistant task threads are durable and reconnect by their original opaque thread ID only
under the same actual project/account/disclosure. `thread/resume` requests `excludeTurns=true`:
Edi keeps its own existing public rows and never synthesizes or replays uncertain scientific calls.
Ordinary work has no task idle/total timeout; individual protocol/startup/auth limits remain bounded.
Preferences AI offers the current-or-last bounded diagnostic JSON and Copy, independently of a
saved project. Project-local settled/final reports continue through the same native writer.

Windows dependency coverage uses `pixi lock --manifest-path tools/deps/assistant-packages/pixi.toml`
and the generated adjacent lock. This dependency-only workspace reuses the same two recipes;
it does not add Windows to the current application/toolchain platforms. Recipe commands use
native Windows environment-variable syntax there and POSIX syntax on the existing platforms.
Backend channels are declared under package.build.backend, not the deprecated top-level field.

## Fitting, research and model lists

`run_fit_sequence` runs edi's standard fitting sequence (ADR-0124) as a native tool for every provider: the view model
starts it through the same FitJob as a fit from the Fit page and adopts it once, with one Undo entry. Its reply carries
the structured `report` and the verbatim `report_table`; each native row carries edi's own tool name (`ediTool`,
stripped from provider input), which the panel's fit card and the display projection key on, whatever a provider calls
the tool. When `report_shown` is true, a `fitSequenceReport` row after the steps shows the stages, the agreement factors and
the values as tables; the tool's own row shows the same tables when it is opened, or at once when there is no such row. The
report's `fits` lists every single fit in the order it ran. `research` answers from edi's catalogue (`data/assistant/research/catalog.json`) before any web page.

Claude and GitHub Copilot run behind edi's runtime translator. When a provider changes the models it offers after edi
read them (Copilot's `config_option_update`), the translator sends `edi/models/updated` with the new list; the view
model reads it with the `model/list` rules and keeps the user's selection.

## Assistant test model

The Qt recorded-transport test runner defaults to GPT-6-Luna with medium effort
in its fresh test settings. Tests can select another available model or effort;
an explicit selection is preserved. Existing recorded observations keep the model
and effort that produced them. No test contacts the model service.

For manual assistant testing, select GPT-6-Luna and medium in the app. Production
preferences remain selectable. Build local development against the matching crysta
checkout with `pixi run -e app app-with-crysta ../crysta`; use the pinned SDK for
release and CI qualification.
