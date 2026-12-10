// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "edi/assistant_limits.hpp"
#include "edi/assistant_files.hpp"
#include "edi/edit.hpp"
#include "edi/model.hpp"
#include "edi/worker.hpp"

namespace edi::assistant {

using JsonText = std::string;

/// A synchronous acknowledgement. Refusals carry a stable code and JSON object describing the field or reason.
struct Reply {
    bool ok = false;
    std::string code;
    JsonText value = "{}";
};

/// The attached project's session identity and monotonic admitted-write revision.
struct Revision {
    std::string project_id;
    std::uint64_t revision = 0;
};

/// A unique owner-thread terminal reservation. Services captured by it outlive it.
/// No method may reenter the controller/provider. Teardown releases unused capacity.
class TerminalRetention {
   public:
    virtual ~TerminalRetention() noexcept = default;
    virtual bool started() noexcept = 0;
    virtual bool settle(const JsonText& terminal) noexcept = 0;
    virtual void quarantine() noexcept = 0;
};

/// Owner-thread services. Callbacks must not reenter the controller; queue the next command instead.
struct Hooks {
    std::function<void(const JsonText&)> event;
    std::function<void(const JsonText&)> provider_request;
    std::function<std::string(const edi::Edit&, bool structural)> apply;
    std::function<std::uint64_t()> monotonic_ms;
    /// Prepare complete UI pending/activity rows and terminal bytes/slots before any async start.
    /// Empty means no additional UI retaining role (ordinary headless hosts only).
    std::function<std::unique_ptr<TerminalRetention>(const JsonText& prospective)> reserve_terminal;
};

/// Shared conversation, approval and trial policy (ADR-0055). The worker outlives this owner-thread object.
class Controller {
   public:
    Controller(edi::work::Worker& worker, Hooks hooks);
    ~Controller();
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;
    /// Borrow a project under a fresh nonempty session ID, or detach with nullptr and an empty ID.
    Reply attach(edi::Project* project, std::string project_id);
    Revision revision() const;
    /// Owner-thread selected bytes, committed atomically only when no assistant work is active.
    Reply update_selected_files(std::string collection_id, std::uint64_t expected_generation,
                                std::vector<SelectedFile> added, const std::vector<std::string>& removed);
    /// Trusted host ACK of this exact admitted message's handles; bytes remain task context.
    Reply consume_selected_files(const std::string& collection_id, std::uint64_t expected_generation,
                                 const std::vector<std::string>& file_ids);
    /// Notify a manual edit, undo, save/readback or publication outside this controller.
    void notify_changed();
    /// Admit a trusted UI action. Provider traffic must use provider_event, never this entry.
    Reply user_command(const JsonText& command);
    /// Admit a normalized provider event; partial arguments never enter this boundary.
    Reply provider_event(const JsonText& event);
    JsonText state() const;
    JsonText context() const;
    /// Selected-file descriptors, bounded independently of the scientific context.
    JsonText selected_file_context() const;
    /// Check deadlines on the owner thread, driven by the host event loop.
    void poll();
    /// Revoke execution and request cancellation; worker settlement arrives separately.
    void cancel();

   private:
    struct State;
    std::shared_ptr<State> state_;
};

/// Incremental Responses SSE decoder. Emits public inference items only, without account/project authority.
class OpenAiStream {
   public:
    using Sink = std::function<void(const JsonText&)>;
    OpenAiStream(std::string turn_id, std::string request_id, Sink sink);
    ~OpenAiStream();
    OpenAiStream(const OpenAiStream&) = delete;
    OpenAiStream& operator=(const OpenAiStream&) = delete;
    Reply feed(std::string_view bytes);
    Reply finish();
    /// Original completed Responses output items, including opaque reasoning, for stateless replay.
    JsonText output() const;

   private:
    struct State;
    std::unique_ptr<State> state_;
};

/// The instructions every assistant provider receives, from data/assistant/instructions.md with this build's commit
/// filled in (ADR-0124).
std::string instructions();

/// The model a provider's composer opens on when no choice is saved: its id, the names a catalogue may list it under,
/// and an effort, from data/assistant/model-defaults.json (ADR-0124). Empty for a provider without one.
struct ModelDefault {
    std::string model;
    std::vector<std::string> names;
    std::string effort;
};
std::optional<ModelDefault> default_model(std::string_view provider);

}  // namespace edi::assistant
