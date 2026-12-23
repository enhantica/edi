// SPDX-License-Identifier: BSD-3-Clause
// Undo and redo (edi ADR-0149): what a step keeps of the project, and the history the steps are in.
//
// `capture` copies the parts of a project an edit may change, `changed_slots` keeps the ones it did change, with
// both sides, and `restore_slots` puts one side back. `History` holds the steps, the revisions they lead between and
// the bounds. Nothing here knows Qt, and nothing here calculates or fits.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "edi/data_source.hpp"
#include "edi/footprint.hpp"
#include "edi/model.hpp"

namespace edi {

// One side of one part of the project, as it was. Made once and never changed, so steps share it.
class SectionState {
   public:
    SectionState() = default;
    SectionState(const SectionState&) = delete;
    SectionState& operator=(const SectionState&) = delete;
    virtual ~SectionState() = default;
    // What it holds, in bytes: the values, texts and rows, not the allocator's own cost.
    virtual std::size_t bytes() const noexcept = 0;
};

// One part of the project an edit changed, before and after. The entity is 0 for the project's own parts. A side is
// null when the project had no such structure or experiment then.
struct Slot {
    std::uint64_t entity = 0;
    Section section = Section::Settings;
    std::shared_ptr<const SectionState> before;
    std::shared_ptr<const SectionState> after;
};

// The parts of a project a footprint names, as they are now.
class Capture {
   public:
    struct Part {
        std::uint64_t entity = 0;
        Section section = Section::Settings;
        std::shared_ptr<const SectionState> state;
    };
    const std::vector<Part>& parts() const noexcept { return parts_; }
    // Adds the parts `wider` has beyond these, taken before anything wrote to them. A structure or an experiment that
    // was not there at first is left out, as it has no earlier side.
    void widen(const Capture& wider);

   private:
    friend Capture capture(Project& project, const Footprint& footprint);
    std::vector<Part> parts_;
    std::vector<std::uint64_t> entities_;  // every structure and experiment there was, in rising order
};

Capture capture(Project& project, const Footprint& footprint);

// What differs between two captures of one footprint, in the order it is put back. Where only values changed in a part,
// its two sides hold those values and not the part.
std::vector<Slot> changed_slots(const Capture& before, const Capture& after);

enum class Side { Before, After };
// Puts one side of `changes` into `project`, or throws std::invalid_argument with nothing changed: a structure or an
// experiment has to be there or not, as the other side says. Values are not compared, as a save rounds them. The
// project's folder, archive and saved times stay. `folder` is the one the changes were taken in (`link_folder`): a
// linked file is found from the present one when a save moved the project since.
void restore_slots(Project& project, const std::vector<Slot>& changes, Side side, const std::string& folder);
// The folder the project's links are relative to.
const std::string& link_folder(const Project& project) noexcept;

// Whether measured data or reflections the project had are gone or replaced after the changes.
bool takes_data_out(const std::vector<Slot>& changes);
// Whether the changes hold measured data the project did not have before them: not the same columns with only the
// calculation state changed, as a fit leaves them.
bool adds_data(const std::vector<Slot>& changes);

// A load's data in `changes`, newly there after them, kept as the place `source` gives for its columns instead
// (edi ADR-0149). False, with nothing changed, when it gives none for some.
bool seal_data(std::vector<Slot>& changes,
               const std::function<std::shared_ptr<const DataSource>(const MeasuredColumns& columns)>& source);
// The data one side of `changes` needs read again before it is put back, and the changes with what was read.
struct DataToRead {
    std::uint64_t entity = 0;
    std::shared_ptr<const DataSource> source;
};
std::vector<DataToRead> data_to_read(const std::vector<Slot>& changes, Side side);
struct DataRead {
    std::uint64_t entity = 0;
    MeasuredColumns columns;
};
std::vector<Slot> with_data(std::vector<Slot> changes, Side side, const std::vector<DataRead>& read);

// Two changes in a row as one: each part from where the first found it to where the second left it.
std::vector<Slot> joined_slots(std::vector<Slot> first, const std::vector<Slot>& then);

// What a save did with the files a project links: each link as it was, seen from the folder `from`, and as it is, seen
// from `to`. Made of the project before and after.
struct LinkMoves {
    std::string from;
    std::string to;
    std::vector<Slot> links;
};
LinkMoves moved_links(Project& before, Project& after);
// An earlier state of the project held beside it (the same identities), moved to the folder the save wrote: it names the
// copy, or no file, where the save made one, and any other file at the place it has.
void rebase_links(Project& held, const LinkMoves& moves);

class History {
   public:
    using Id = std::uint64_t;
    using Revision = std::uint64_t;

    struct Limits {
        std::size_t steps = 20;
        std::size_t bytes = 200'000'000;
    };

    // What a step needs beyond the project, such as a scan's result files. The app's own.
    struct Extra {
        Extra() = default;
        Extra(const Extra&) = delete;
        Extra& operator=(const Extra&) = delete;
        virtual ~Extra() = default;
        virtual std::size_t bytes() const noexcept { return 0; }
    };

    struct Step {
        Id id = 0;
        std::string label;       // the name Undo shows, a key the app translates
        bool assistant = false;  // the assistant's own action
        bool partly = false;     // an edit with no way back took some of its parts
        Revision from = 0;       // the project's revision the step leads from, and the one it leads to
        Revision to = 0;
        std::vector<Slot> changes;
        std::string folder;  // link_folder() as the changes were taken
        std::shared_ptr<Extra> extra;

        bool empty() const noexcept { return changes.empty() && extra == nullptr; }
    };

    History() = default;
    explicit History(Limits limits) : limits_(limits) {}

    // --- The stacks, oldest step first. Refer to a step by its id: a position shifts when old steps go. ---
    const std::vector<Step>& undo_steps() const noexcept { return undo_; }
    const std::vector<Step>& redo_steps() const noexcept { return redo_; }
    const Step* next_undo() const noexcept { return undo_.empty() ? nullptr : &undo_.back(); }
    const Step* next_redo() const noexcept { return redo_.empty() ? nullptr : &redo_.back(); }
    const Step* find(Id id) const noexcept;
    Step* find(Id id) noexcept;

    // --- Revisions ---
    Revision revision() const noexcept { return revision_; }
    Revision saved_revision() const noexcept { return saved_; }
    bool modified() const noexcept { return revision_ != saved_; }
    void mark_saved() noexcept { saved_ = revision_; }
    // For a copy taken before `later` went on: what was saved since stays so, and no number of `later` is given again.
    void follow(const History& later) noexcept {
        saved_ = later.saved_;
        next_id_ = later.next_id_ > next_id_ ? later.next_id_ : next_id_;
        next_revision_ = later.next_revision_ > next_revision_ ? later.next_revision_ : next_revision_;
    }
    // A change no step takes back: a new revision that no step leads to.
    void mark_changed() noexcept;

    // Adds a step from the present revision to a new one and returns its id. The redo steps go, and the oldest steps
    // beyond the bounds. A step that changed nothing is not added and returns 0.
    Id commit(Step step);
    // Gives the newest step other parts, as more was written since it was added; with none left it goes. False when
    // another step or revision followed it.
    bool amend(Id id, std::vector<Slot> changes);
    // What is left of `steps`, oldest first, once an edit with no way back made `changes` and left `project`. Every
    // part it changed goes from both sides, and the fit record with any measured data; then each step is undone and
    // redone on a copy, newest first, and at the first that does not hold it and the older ones go.
    static std::vector<Step> after_one_way(std::vector<Step> steps, const Project& project,
                                           const std::vector<Slot>& changes);
    // The edit itself: what is left of the undo steps, led to a revision no step or save had before. No redo step
    // stays.
    void commit_one_way(std::vector<Step> left) noexcept;
    // Adds what followed from the newest step to it, at a new revision. False when another step or revision followed
    // it.
    bool extend(Id id, std::vector<Slot> changes);
    // Takes back the newest step, whose edit was refused after all, and gives back the steps its commit dropped. What
    // is held for that has an allowance as large as the bounds, the oldest going first. False when another step or
    // revision followed it.
    bool take_back(Id id);
    // Lets go of what `take_back` would need for the step and those before it: the edits stand.
    void settle(Id id) noexcept;
    // The step went back, or forward again: it moves to the other stack. Called once the project holds that side.
    void undone(Id id);
    void redone(Id id);
    // Drops a step without putting anything back; the project stays at its revision.
    void drop(Id id);
    // Drops every undo step newer than `id`, which are a trial's that its own restore took back.
    void drop_after(Id id);
    // Runs `keep` on every step; a step it returns false for goes. `keep` may change the step's parts.
    void revise(const std::function<bool(Step&)>& keep);

    // --- The assistant's trial: its steps stay apart until it is accepted ---
    bool trial_open() const noexcept { return trial_.has_value(); }
    void open_trial();
    // The trial's steps join the undo steps. When some of its first ones went for the bounds, every step older than
    // the trial goes too, as it would be undone on a state it did not make.
    void accept_trial();
    // The trial's steps go, and the redo steps it set aside return, at the revision it opened at.
    void reject_trial() noexcept;

    // --- A fit shown step by step: what it writes on the way is no step of the project's ---
    bool shown_open() const noexcept { return shown_ != nullptr; }
    // The stacks and the revision are set aside. Until the end the bounds take no step. Every step made from now on has
    // the id returned or a larger one.
    Id open_shown();
    // The history as it was at the start, for the one step the fit is.
    void keep_shown();
    // The history as it was at the start, with the steps made since that are not `own`, and an Undo or Redo of an
    // earlier step made since.
    void end_shown(const std::function<bool(const Step&)>& own);
    // Puts back the redo steps an `own` step cleared: only the user's own next edit ends what the user can redo.
    void recall_redo(const std::function<bool(const Step&)>& own);
    // `step` under the redo steps, which stay.
    Id commit_below_redo(Step step);

    void clear() noexcept;

    const Limits& limits() const noexcept { return limits_; }
    void set_limits(Limits limits);
    // What the steps hold, a part two steps share counted once; those held for a refused edit are counted too.
    std::size_t bytes() const;
    static std::size_t bytes(const Step& step);
    // Whether no edit's calculation is still due: nothing is kept for one to give back.
    bool settled() const noexcept { return unsettled_.empty(); }
    // Whether so many edits wait for their calculation, or what they keep and the steps are so large, that one more
    // could push out a step a refusal has to give back.
    bool pending_full() const;

    // A save copied linked data or wrote it into the project: every step follows (rebase_links).
    void rebase(const struct LinkMoves& moves);

   private:
    struct Trial {
        Revision opened_at = 0;
        std::size_t older = 0;  // the undo steps below it
        bool trimmed = false;
        std::vector<Step> redo;
    };
    // What an edit's commit took from the stacks: the redo steps, and the oldest undo steps beyond the bounds.
    struct Unsettled {
        Id id = 0;
        bool trimmed = false;  // whether the trial had lost steps before it
        std::vector<Step> redo;
        std::vector<Step> gone;
    };

    // The redo steps a step made while a fit is shown cleared, and that step without its changes.
    struct Cleared {
        Step by;
        bool trial = false;  // made inside the open trial
        std::vector<Step> redo;
    };

    void trim();
    // The history set aside, with the present trial's state and with no number given again.
    History set_aside() const;
    // Puts on this history what was made on it since `first`: `undo` and `redo` are the stacks as they are now.
    void add_since(const std::vector<Step>& undo, const std::vector<Step>& redo, Id first,
                   const std::function<bool(const Step&)>& own);
    std::vector<Step> take_cleared(bool trial, std::vector<Step> redo, const std::function<bool(const Step&)>& own);

    Limits limits_{};
    std::vector<Step> undo_;
    std::vector<Step> redo_;
    std::optional<Trial> trial_;
    std::shared_ptr<const History> shown_;  // the history as a shown fit found it, while one is open
    std::vector<Cleared> cleared_;          // by the steps made while it is open, oldest first
    std::vector<Unsettled> unsettled_;  // the edits whose calculation is still due, oldest first
    Id next_id_ = 1;
    Revision next_revision_ = 1;
    Revision revision_ = 0;
    Revision saved_ = 0;
};

}  // namespace edi
