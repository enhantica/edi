// SPDX-License-Identifier: BSD-3-Clause
// A model check of the Windows Maintenance Tool handoff, edi ADR-0109 decision 9. Each step of the decision's table
// is one operation below, named after its row, and each of the decision's rules is a switch in `Rules`. Every
// interleaving of two writers is explored. Each writer may suffer a fault after any operation (one, or two where a
// scenario says so): the operation fails, the writer's process is killed, or its helper is killed or its wait on the
// writer fails. At step 1 the record reader may fail; at the update's check of its staged copy the copy may be lost,
// with a working retry or not; the purge may leave a file; the finish callback may fail to stop the deferred deletion,
// which may find the tool held or fail to delete the folder. The app decides its recovery before its helper takes the
// installation, as it does, and without the rule reads the record's digest apart from its contents. Invariants:
//   one writer      no two writers change the installation at the same time; the Framework's deferred deletion never
//                   deletes a file it did not remove; once every writer has ended the installation is free to take;
//   verified only   the app opens no tool but a signed one a valid record names, puts in place nothing else, never
//                   under a record a run published before a commit that did not happen, and never moves an
//                   unrecorded tool back; the scripts and the app read every record alike;
//   recovery kept   a run that ends without success leaves the last committed recovery inputs as they were; once
//                   every writer has ended, the app reports the installation as managed, and its recovery leaves a
//                   signed tool that opens wherever one opened at the start, without another release;
//   no orphans      a later clean update leaves only its own files, and a whole removal leaves nothing it removed.
// `everyRuleIsNeeded` turns each rule off in turn and requires a scenario the design passes to fail without it. The
// model is the table, not the scripts: tools/installer/maintenancescript.qs, Installer.qs and
// app/src/desktop_updates.cpp follow it step by step.
#include <QtTest/QtTest>

#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace {

// Contents: signed tools (L shipped before records), the Framework's own bytes F, and a partial or wrong file X.
const std::set<std::string> signed_tools{"L", "D1", "D2", "D3", "D9"};
bool is_signed(const std::string& c) { return signed_tools.count(c) > 0; }

// The decision's rules, each on in the design.
struct Rules {
    bool writer_holds_a_handle = true;      // a run's or removal's helper gives its writer a handle to the mutex
    bool abandoned_is_busy = true;          // an abandoned mutex is never taken
    bool checked_wait = true;               // a helper whose wait on its writer fails ends without letting go
    bool app_renames_in_helper = true;      // the app's helper makes its renames, so no handle outlives them
    bool helper_revalidates = true;         // the app's helper checks the record and files it decided on are unchanged
    bool one_record_read = true;            // the app's decision and the record digest it hands on come from one read
    bool stop_deletion = true;              // the finish callback stops the deferred deletion while the removal runs
    bool holder_waits_for_deletion = true;  // a removal's helper lets go only once no deferred deletion runs, however long
    bool record_needs_recovery_copy = true; // 5b publishes a record, and hands a copy over, only with its recovery copy
    bool replace_unrecorded = true;         // the app replaces any tool that is not <D> with a checked <D>
    bool no_record_before_commit = true;    // an update with no record publishes one only at 5b, as any update does
    bool stage_unrecorded = true;           // with no record, step 4 stages one bound to its release, and its copy
    bool staged_needs_commit = true;        // a staged record counts only once its release is the committed one
    bool managed_before_recovery = true;    // the app reports availability before its recovery runs
    bool recovery_before_record = true;     // the recovery copy, then the record, then the last update's inputs go
    bool strict_record = true;              // a record vouches only as a whole: a digest line, then a digest or "none"
    bool one_raw_record_rule = true;        // the scripts read the record's bytes as the app does, not decoded text
    bool unpublished_record_hands_nothing = true;  // a record that cannot be published registers no candidate
    bool owner_only_retires = true;         // a run that did not take the installation retires nothing
    bool fresh_needs_empty_folder = true;   // a first installation finds no installation in the folder
    bool fresh_records_before_commit = true;
};
// Two checks stay in the code without being rules here, as no scenario needs them alone: an update needs
// `components.xml` (it guards the Framework's own registration, which no invariant covers); and the app's helper
// re-reads each file's SHA-256 (the record check below covers what the model can change). Step 1 promotes a staged
// record only where no record file is, so no reading of the record decides it.

enum class Kind { Update, Fresh, App, Removal, AppStart };
enum class Lock { Free, Owned, Abandoned };

struct Writer {
    Kind kind = Kind::Update;
    std::string release;
    int faults = 1;
    int pc = 0;
    bool done = false;
    bool helper = false;
    bool handle = false;
    bool session = false;
    bool rolling_back = false;
    std::string registered;
    std::string token;
    std::string source;
    bool aside = false;
    bool aside_recorded = false;
    bool wrote = false;
    bool placed = false;
    bool exe_seen = false;
    bool managed = false;
    bool unrecorded = false;
    bool published_early = false; // this run published a record before its commit (without the staging rule)
    bool staged = false;          // this run staged a record and its recovery copy (step 4)
    std::string decided_on;       // the record and files the app's decision read
    std::string authority;        // the record contents the app's decision parsed
    std::string inputs;
};

struct State {
    std::map<std::string, std::string> files;
    bool folder = true;
    Lock lock = Lock::Free;
    int owner = -1;
    std::vector<Writer> writers;
    int tmp_count = 0;
    int deletion = -1;            // the deferred deletion's step: -1 none, 0..3 running
    bool gui_handle = false;
    bool uncommitted_record = false;  // the record was published by a run before a commit that has not happened
    std::set<std::string> removed_files;
    std::string key() const {
        std::string k;
        for (const auto& [name, c] : files) k += name + "=" + c + ";";
        k += (folder ? "F" : "f") + std::to_string(int(lock)) + ":" + std::to_string(owner) + ":" +
             std::to_string(tmp_count) + ":" + std::to_string(deletion) +
             (gui_handle ? "G" : "") + (uncommitted_record ? "U" : "");
        for (const auto& n : removed_files) k += "~" + n;
        for (const Writer& w : writers)
            k += "|" + std::to_string(int(w.kind)) + std::to_string(w.pc) + "." + std::to_string(w.faults) +
                 (w.done ? "d" : "") + (w.helper ? "h" : "") + (w.handle ? "H" : "") + (w.session ? "s" : "") +
                 (w.rolling_back ? "r" : "") + (w.wrote ? "w" : "") + (w.placed ? "p" : "") +
                 (w.exe_seen ? "e" : "") + (w.managed ? "m" : "") + (w.unrecorded ? "u" : "") +
                 (w.published_early ? "E" : "") + (w.staged ? "S" : "") + (w.aside_recorded ? "R" : "") +
                 w.registered + "/" + w.source + (w.aside ? "a" : "") + "/" + w.decided_on + "/" + w.authority + "/" + w.inputs;
        return k;
    }
};

struct Record {
    std::string signed_tool, previous;
};

std::string content(const State& s, const std::string& name) {
    const auto it = s.files.find(name);
    return it == s.files.end() ? std::string() : it->second;
}

// The record's one validity rule over its bytes: "<signed tool>|<previous or none>", nothing more. A leading "~"
// stands for a byte-order mark, which only a reader of decoded text skips; a lax reader takes the first two fields.
std::optional<Record> record_of(const State& s, const Rules& r, bool script = false) {
    // Where no record file is, a staged record of the committed release ("app") names its tool, replacing none.
    if (!s.files.count("record") && s.files.count("staged") &&
        (content(s, "staged") == content(s, "app") || !r.staged_needs_commit))
        return Record{content(s, "staged"), "none"};
    std::string text = content(s, "record");
    if (script && !r.one_raw_record_rule && !text.empty() && text[0] == '~') text = text.substr(1);
    const auto bar = text.find('|');
    if (bar == std::string::npos) return std::nullopt;
    Record rec{text.substr(0, bar), text.substr(bar + 1)};
    if (!r.strict_record) {
        const auto extra = rec.previous.find('|');
        if (extra != std::string::npos) rec.previous = rec.previous.substr(0, extra);
        return rec;
    }
    if (!is_signed(rec.signed_tool) || rec.previous.empty() || rec.previous.find('|') != std::string::npos)
        return std::nullopt;
    return rec;
}

std::string app_opens(const State& s, const Rules& r) {
    if (content(s, "app") == "L") return content(s, "exe");  // the app from before records opens the tool in place
    const auto rec = record_of(s, r);
    const std::string exe = content(s, "exe");
    if (!rec || exe.empty()) return {};
    return exe == rec->signed_tool || (rec->previous != "none" && exe == rec->previous) ? exe : std::string();
}

bool is_run_file(const std::string& n) {
    return n == "A" || n == "part" || n.rfind("B:", 0) == 0 || n == "repair" || n == "recpart" || n == "staged";
}
bool is_recovery_copy(const std::string& n) { return n.rfind("rec:", 0) == 0; }
bool is_recovery_input(const std::string& n) {
    return n == "record" || n == "new" || n.rfind("tmp:", 0) == 0 || is_recovery_copy(n);
}
std::string recovery_inputs(const State& s) {
    std::string k;
    for (const auto& [n, c] : s.files)
        if (is_recovery_input(n)) k += n + "=" + c + ";";
    return k;
}
void erase_if(State& s, bool (*match)(const std::string&)) {
    for (auto it = s.files.begin(); it != s.files.end();) it = match(it->first) ? s.files.erase(it) : std::next(it);
}

struct Model {
    Rules rules;
    std::vector<std::string> violations;
    bool recoverable_before = true;
    int states = 0;
    void fail(const std::string& what, const State& s) {
        if (violations.size() < 20) violations.push_back(what + "  @ " + s.key());
    }

    bool any_handle(const State& s) const {
        if (s.gui_handle) return true;
        for (const Writer& w : s.writers)
            if (w.handle) return true;
        return false;
    }

    // The mutex (decision 9, ownership): a free one is taken; an owned or abandoned one is busy. It lives while a
    // process holds a handle; when the last one closes it is gone, and the next asker makes a fresh one.
    bool acquire(State& s, int i) {
        if (s.lock == Lock::Owned) return false;
        if (s.lock == Lock::Abandoned && rules.abandoned_is_busy) return false;
        Writer& w = s.writers[i];
        s.lock = Lock::Owned;
        s.owner = i;
        w.helper = true;
        w.handle = w.kind == Kind::App ? !rules.app_renames_in_helper : rules.writer_holds_a_handle;
        w.session = true;
        w.inputs = recovery_inputs(s);
        return true;
    }
    void helper_ends(State& s, int i, bool keep) {
        Writer& w = s.writers[i];
        w.helper = false;
        if (s.owner != i) return;
        if (keep && any_handle(s)) {
            s.lock = Lock::Abandoned;
        } else {
            s.lock = Lock::Free;
            s.owner = -1;
        }
    }
    void close_handles(State& s) {
        if (s.lock == Lock::Abandoned && !any_handle(s)) {
            s.lock = Lock::Free;
            s.owner = -1;
        }
    }
    // The writer's process ends; its handle closes. A run's helper then lets go; a removal's waits for the deferred
    // deletion, with the rule, and lets go when that has ended. The app's process lives on.
    void end_process(State& s, int i) {
        Writer& w = s.writers[i];
        w.done = true;
        w.session = false;
        if (w.kind == Kind::App) {
            if (w.handle) s.gui_handle = true;
            w.handle = false;
            if (w.helper) helper_ends(s, i, false);
            close_handles(s);
            return;
        }
        w.handle = false;
        if (w.kind == Kind::Removal && w.helper && s.owner == i && s.deletion >= 0 && rules.holder_waits_for_deletion) {
            // the helper stays, waiting for as long as a deletion runs
        } else if (w.kind == Kind::Removal && w.helper && s.owner == i && w.pc >= 5) {
            removal_tidy(s, i);  // without the rule: its deadline has passed, and it tidies beside a running deletion
        } else if (w.helper) {
            helper_ends(s, i, false);
        }
        close_handles(s);
    }
    static bool owns(const State& s, int i) { return s.writers[i].session; }

    void one_writer(const State& s, int i) {
        for (int j = 0; j < int(s.writers.size()); ++j)
            if (j != i && s.writers[j].session && !s.writers[j].done) fail("two writers at once", s);
    }

    bool use_fault(Writer& w, int fault) {
        if (fault == 0) return true;
        if (w.faults == 0) return false;
        --w.faults;
        return true;
    }

    void step(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        if (fault == 2) {
            if (w.pc == 2 && (w.kind == Kind::Update || w.kind == Kind::Fresh) && !w.rolling_back) s.files["A"] = "X";
            if (w.kind == Kind::Update && w.pc == 9 && s.files.count(w.registered)) s.files["new"] = "X";
            if (w.kind == Kind::Update && (w.rolling_back || w.pc < 4)) check_inputs_kept(s, i);
            if (w.kind == Kind::App) w.handle = false;
            end_process(s, i);
            if (w.kind == Kind::App) s.gui_handle = false;
            close_handles(s);
            return;
        }
        switch (w.kind) {
        case Kind::Update: update(s, i, fault); break;
        case Kind::Fresh: fresh(s, i, fault); break;
        case Kind::App: app(s, i, fault); break;
        case Kind::Removal: removal(s, i, fault); break;
        case Kind::AppStart: app_start(s, i); break;
        }
    }

    // A run that ends without success leaves the last committed recovery inputs as they were.
    void check_inputs_kept(const State& s, int i) {
        const Writer& w = s.writers[i];
        if (w.session && w.inputs.find("record=") != std::string::npos && recovery_inputs(s) != w.inputs)
            fail("a run that did not succeed changed the last recovery inputs", s);
    }

    void roll_back(State& s, int i) {
        Writer& w = s.writers[i];
        if (w.pc == 100) {
            one_writer(s, i);
            s.files.erase("A");
            w.pc = 101;
            return;
        }
        if (owns(s, i) || !rules.owner_only_retires) {
            if (owns(s, i)) one_writer(s, i);
            if (owns(s, i) && s.files.count("staged")) s.files.erase("rec:" + content(s, "staged"));  // this run's
            erase_if(s, is_run_file);
            if (owns(s, i) && w.kind == Kind::Fresh && rules.fresh_records_before_commit) s.files.erase("record");
            if (owns(s, i) && w.unrecorded && !rules.no_record_before_commit) {  // the reviewed code: by its reading
                s.files.erase("record");
                s.files.erase("rec:" + w.release);
                if (w.published_early) s.uncommitted_record = false;
            }
        }
        if (w.kind == Kind::Update) check_inputs_kept(s, i);
        end_process(s, i);
    }
    static void start_rollback(Writer& w) {
        w.rolling_back = true;
        w.pc = 100;
    }
    static void busy(Writer& w) {
        w.rolling_back = true;
        w.pc = 101;
    }

    void update(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        const std::string& R = w.release;
        if (w.rolling_back) return roll_back(s, i);
        switch (w.pc) {
        case 0:
            if (!acquire(s, i)) return busy(w);
            w.token = std::to_string(i);
            w.pc = 1;
            return;
        case 1:  // 1. the installation is still there; the strict retire command; the record read (fault 3: the
                 // reader fails, which stops the run, or without the rule reads as no record)
            if (fault == 1 || !s.files.count("app")) {
                helper_ends(s, i, false);
                w.session = false;
                return busy(w);
            }
            one_writer(s, i);
            // A staged record of the committed release, with its recovery copy, becomes the record; only where no
            // record file is. Whatever else is staged is a run file.
            if (rules.stage_unrecorded && !s.files.count("record") && s.files.count("staged") &&
                content(s, "staged") == content(s, "app") && content(s, "rec:" + content(s, "staged")) == content(s, "staged"))
                s.files["record"] = content(s, "staged") + "|none";
            erase_if(s, is_run_file);
            w.unrecorded = fault == 3 || !s.files.count("record");  // a reader that fails misreads it as none
            w.pc = 2;
            return;
        case 2:
            one_writer(s, i);
            s.files["A"] = fault == 1 ? "X" : R;
            if (fault == 1) return start_rollback(w);
            w.pc = 3;
            return;
        case 3:  // 4. the check publishes B; an update publishes no record before its commit
            if (fault == 1 || content(s, "A") != R) return start_rollback(w);
            one_writer(s, i);
            s.files["B:" + w.token] = R;
            w.registered = "B:" + w.token;
            if (w.unrecorded && !rules.no_record_before_commit) {  // the reviewed code: a record before the commit
                s.files["rec:" + R] = R;
                s.files["record"] = R + "|none";
                s.uncommitted_record = true;
                w.published_early = true;
            } else if (rules.stage_unrecorded && !s.files.count("record")) {  // the operation looks for no record file
                s.files["rec:" + R] = R;
                s.files["staged"] = R;
                w.staged = true;
            }
            w.pc = 4;
            return;
        case 4:
            if (fault == 1) return start_rollback(w);
            one_writer(s, i);
            s.files["app"] = R;
            if (w.published_early) s.uncommitted_record = false;
            w.pc = 5;
            return;
        case 5:
            one_writer(s, i);
            if (fault == 1 || fault == 3 || content(s, w.registered) != R) {
                s.files.erase(w.registered);
                w.registered = "none";
                s.files["A"] = fault == 3 ? "X" : R;
                if (content(s, "A") == R) {
                    w.registered = "B:" + w.token + "b";
                    s.files[w.registered] = R;
                }
            }
            w.pc = 6;
            return;
        case 6:
            one_writer(s, i);
            if (content(s, "A") == R && fault != 1) {
                if (!rules.recovery_before_record) erase_if(s, is_recovery_copy);
                s.files["rec:" + R] = R;
            }
            w.placed = content(s, "rec:" + R) == R;
            s.files.erase("A");
            w.pc = 7;
            return;
        case 7: {  // 5b. the record, only with this update's recovery copy
            one_writer(s, i);
            const bool way = rules.record_needs_recovery_copy ? w.placed : w.placed || content(s, w.registered) == R;
            if (!way) {
                w.registered = "none";
                w.pc = 9;
                return;
            }
            const auto old = record_of(s, rules, true);
            const std::string exe = content(s, "exe");
            const std::string previous = old && (exe == old->signed_tool || exe == old->previous) ? exe : "none";
            s.files["recpart"] = R + "|" + previous;
            if (fault == 1) {
                if (rules.unpublished_record_hands_nothing) w.registered = "none";
                w.pc = 9;
                return;
            }
            s.files["record"] = s.files["recpart"];
            s.files.erase("recpart");
            s.files.erase("staged");
            w.pc = 8;
            return;
        }
        case 8:
            one_writer(s, i);
            if (w.placed) {
                for (auto it = s.files.begin(); it != s.files.end();) {
                    const std::string& n = it->first;
                    const bool stale = n == "new" || n.rfind("tmp:", 0) == 0 || (is_recovery_copy(n) && n != "rec:" + R);
                    it = stale ? s.files.erase(it) : std::next(it);
                }
            }
            w.pc = 9;
            return;
        case 9:
            one_writer(s, i);
            if (w.registered != "none" && s.files.count(w.registered) && fault != 1) {
                s.files["new"] = s.files[w.registered];
                s.files.erase(w.registered);
                w.wrote = true;
            }
            w.pc = w.wrote ? 10 : 12;
            return;
        case 10:
            one_writer(s, i);
            if (fault == 1) {
                w.pc = 12;
                return;
            }
            if (s.files.count("exe")) s.files["tmp:" + std::to_string(s.tmp_count++)] = s.files["exe"];
            s.files.erase("exe");
            w.pc = 11;
            return;
        case 11:
            one_writer(s, i);
            if (fault != 1 && s.files.count("new")) {
                s.files["exe"] = s.files["new"];
                s.files.erase("new");
            }
            w.pc = 12;
            return;
        case 12:
            return end_process(s, i);
        }
    }

    void fresh(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        const std::string& R = w.release;
        if (w.rolling_back) return roll_back(s, i);
        switch (w.pc) {
        case 0:
            if (!acquire(s, i)) return busy(w);
            w.token = "f" + std::to_string(i);
            w.pc = 1;
            return;
        case 1:
            if (fault == 1 || (rules.fresh_needs_empty_folder && (s.files.count("app") || s.files.count("exe")))) {
                helper_ends(s, i, false);
                w.session = false;
                return busy(w);
            }
            one_writer(s, i);
            erase_if(s, is_run_file);
            w.pc = 2;
            return;
        case 2:
            one_writer(s, i);
            s.folder = true;
            s.files["A"] = fault == 1 ? "X" : R;
            if (fault == 1) return start_rollback(w);
            w.pc = 3;
            return;
        case 3:
            if (fault == 1 || content(s, "A") != R) return start_rollback(w);
            one_writer(s, i);
            s.files["B:" + w.token] = R;
            w.registered = "B:" + w.token;
            if (rules.fresh_records_before_commit) s.files["record"] = R + "|none";
            w.pc = 4;
            return;
        case 4:
            one_writer(s, i);
            s.files["app"] = R;
            s.files["exe"] = (fault == 1 || !s.files.count(w.registered)) ? "F" : s.files[w.registered];
            s.files.erase(w.registered);
            w.pc = 5;
            return;
        case 5:
            one_writer(s, i);
            if (content(s, "exe") != R && content(s, "A") == R && fault != 1) s.files["exe"] = R;
            if (!rules.fresh_records_before_commit && fault != 1) s.files["record"] = R + "|none";
            s.files.erase("A");
            w.pc = 6;
            return;
        case 6:
            return end_process(s, i);
        }
    }

    std::string recovery_source(const State& s, bool& aside, bool& aside_recorded) const {
        aside = aside_recorded = false;
        const auto rec = record_of(s, rules);
        if (!rec) return {};
        const std::string exe = content(s, "exe");
        const std::string D = rec->signed_tool, P = rec->previous;
        const auto first = [&](const std::string& digest) {
            for (const auto& [n, c] : s.files)
                if (n.rfind("tmp:", 0) == 0 && c == digest) return n;
            return std::string();
        };
        if (exe.empty()) {
            if (content(s, "new") == D) return "new";
            if (!first(D).empty()) return first(D);
            if (content(s, "rec:" + D) == D) return "rec:" + D;
            if (P != "none" && !first(P).empty()) return first(P);
            return {};
        }
        const bool previous = P != "none" && P != D && exe == P;
        if (exe != D && (previous || rules.replace_unrecorded)) {
            aside = true;
            aside_recorded = previous;
            if (content(s, "new") == D) return "new";
            if (content(s, "rec:" + D) == D) return "rec:" + D;
        }
        return {};
    }
    // What the app's decision read: the record and the files it chose.
    static std::string authority_of(const State& s) { return content(s, "record") + "+" + content(s, "staged"); }
    std::string decision_basis(const State& s, const Writer& w) const {
        return w.authority + "#" + content(s, w.source) + "#" + content(s, "exe");
    }

    // The app's recovery: it decides from what it reads, then its helper takes the installation and, with the rule,
    // checks that the record and the chosen files are what the decision read before it renames.
    void app(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        switch (w.pc) {
        case 0:
            if (!s.files.count("app")) {
                w.done = true;
                return;
            }
            w.source = recovery_source(s, w.aside, w.aside_recorded);
            w.authority = authority_of(s);
            w.decided_on = decision_basis(s, w);
            if (w.source.empty()) {
                w.done = true;
                return;
            }
            w.pc = rules.one_record_read ? 1 : 6;
            return;
        case 6:  // the reviewed code: the record's digest is read again, apart from the contents the decision parsed
            w.authority = authority_of(s);
            w.decided_on = decision_basis(s, w);
            w.pc = 1;
            return;
        case 1:
            if (!acquire(s, i)) {
                w.done = true;
                return;
            }
            w.pc = 2;
            return;
        case 2:
            if (rules.helper_revalidates && authority_of(s) + "#" + content(s, w.source) + "#" + content(s, "exe") != w.decided_on)
                return end_process(s, i);
            if (!rules.helper_revalidates && (content(s, w.source).empty() || (w.aside && content(s, "exe").empty())))
                return end_process(s, i);  // without the rule only the files' presence is checked
            w.pc = w.aside ? 3 : 4;
            return;
        case 3:
            if (fault == 1 || !w.helper) return end_process(s, i);
            one_writer(s, i);
            s.files["tmp:app"] = s.files["exe"];
            s.files.erase("exe");
            w.pc = 4;
            return;
        case 4:
            if (fault == 1 || !w.helper) {
                if (w.aside && !s.files.count("exe") && w.helper && w.aside_recorded) {
                    one_writer(s, i);
                    s.files["exe"] = s.files["tmp:app"];
                    s.files.erase("tmp:app");
                }
                return end_process(s, i);
            }
            one_writer(s, i);
            if (const auto rec = record_of(s, Rules{});
                !rec || (content(s, w.source) != rec->signed_tool && content(s, w.source) != rec->previous))
                fail("the app puts in place a file the record does not name", s);
            if (s.uncommitted_record || (!s.files.count("record") && content(s, "staged") != content(s, "app")))
                fail("the app recovers under a record of a release not committed", s);
            s.files["exe"] = s.files[w.source];
            s.files.erase(w.source);
            w.pc = 5;
            return;
        case 5:
            return end_process(s, i);
        }
    }

    void app_start(State& s, int i) {
        const auto kept = [&] {
            bool aside = false, recorded = false;
            return !recovery_source(s, aside, recorded).empty();
        };
        switch (s.writers[i].pc) {
        case 0:
            if (!rules.managed_before_recovery) start_worker(s);
            s.writers[i].exe_seen = s.files.count("exe") > 0;
            s.writers[i].pc = 1;
            return;
        case 1:
            s.writers[i].managed = s.writers[i].exe_seen || kept();
            s.writers[i].pc = 2;
            s.writers[i].done = true;
            if (rules.managed_before_recovery) start_worker(s);
            return;
        }
    }
    static void start_worker(State& s) {
        Writer worker;
        worker.kind = Kind::App;
        s.writers.push_back(worker);
    }

    // A removal: it takes the installation when the Framework sets it running, before its first undo, or is cancelled
    // there; it undoes, and the Framework starts its deferred deletion, which runs from then on but cannot delete the
    // tool while the removal's process runs it. The finish callback stops the deletion (it may fail to) and purges (a
    // held file may stay). Its helper, once the removal has ended, waits while any deletion runs, then removes the
    // tool and the empty folder and lets go.
    bool removal_runs(const State& s) const {
        for (const Writer& w : s.writers)
            if (w.kind == Kind::Removal && !w.done) return true;
        return false;
    }
    static void snapshot(State& s) {
        for (const auto& [n, c] : s.files) s.removed_files.insert(n + "=" + c);
    }
    void removal(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        switch (w.pc) {
        case 0:
            if (!acquire(s, i)) {
                w.done = true;
                return;
            }
            w.pc = 1;
            return;
        case 1:
            if (!s.files.count("app")) return end_process(s, i);
            one_writer(s, i);
            if (fault == 1) return end_process(s, i);
            s.files.erase("app");
            w.pc = 2;
            return;
        case 2:  // the Framework starts the deferred deletion before the finish callback
            s.removed_files.clear();
            snapshot(s);
            s.deletion = 0;
            w.pc = 3;
            return;
        case 3:  // the finish callback stops the deletion and proves it gone, or fails to
            if (rules.stop_deletion && fault != 1) s.deletion = -1;
            w.pc = 4;
            return;
        case 4:  // the purge; a failed one leaves a recovery copy
            one_writer(s, i);
            for (auto it = s.files.begin(); it != s.files.end();) {
                const bool keep = it->first == "exe" || (fault == 1 && is_recovery_copy(it->first));
                it = keep ? std::next(it) : s.files.erase(it);
            }
            snapshot(s);
            w.pc = 5;
            return;
        case 5:
            return end_process(s, i);
        }
    }
    void deletion_step(State& s, int fault) {
        const auto removed = [&](const std::string& n) { return s.removed_files.count(n + "=" + content(s, n)) > 0; };
        switch (s.deletion) {
        case 0:  // delete the tool by name, again until it is not there; the running or a held one waits
            if (fault == 1) return;
            if (s.files.count("exe")) {
                if (removal_runs(s)) return;
                if (!removed("exe")) fail("the deferred deletion deletes a tool it did not remove", s);
                s.files.erase("exe");
            } else {
                s.deletion = 1;
            }
            return;
        case 1:
            s.deletion = s.files.empty() ? 2 : 3;
            return;
        case 2:
            if (fault != 1) {
                for (const auto& [n, c] : s.files)
                    if (!removed(n)) fail("the deferred deletion deletes another installation's " + n, s);
                s.files.clear();
                s.folder = false;
            }
            s.deletion = 3;
            return;
        case 3:  // it has ended; a removal's helper that waited tidies and lets go
            s.deletion = -1;
            for (int j = 0; j < int(s.writers.size()); ++j) {
                const Writer& w = s.writers[j];
                if (w.kind == Kind::Removal && w.done && s.owner == j && w.helper) removal_tidy(s, j);
            }
            return;
        }
    }
    // A removal that has ended with no deletion left: its helper removes the tool and the empty folder, and lets go.
    void removal_tidy(State& s, int j) {
        s.files.erase("exe");
        if (s.files.empty()) s.folder = false;
        helper_ends(s, j, false);
    }

    void check_state(const State& s) {
        const std::string opens = app_opens(s, rules);
        if (!opens.empty() && !is_signed(opens)) fail("the app opens an unsigned tool " + opens, s);
        const auto app_reads = record_of(s, rules), script_reads = record_of(s, rules, true);
        if (app_reads.has_value() != script_reads.has_value()) fail("the scripts and the app read a record differently", s);
    }

    void check_end(State s, bool installed_before) {
        if (s.lock != Lock::Free) fail("the installation stays blocked once every writer has ended", s);
        bool removal_ran = false, removal_whole = false;
        for (const Writer& w : s.writers) {
            if (w.kind == Kind::Removal && w.pc >= 5 && w.done) {
                removal_ran = true;
                removal_whole |= w.faults > 0;
            }
            if (w.kind == Kind::AppStart && w.done && !w.managed && !app_opens(s, rules).empty())
                fail("the app reports a managed installation as unmanaged", s);
        }
        if (removal_ran) {
            if (removal_whole)
                for (const auto& entry : s.removed_files) {
                    const std::string name = entry.substr(0, entry.find('='));
                    if (entry == name + "=" + content(s, name)) fail("a whole removal left " + name, s);
                }
            return;
        }
        if (!s.files.count("app")) return;
        s.lock = Lock::Free;
        s.owner = -1;
        s.gui_handle = false;
        s.writers.clear();
        const auto drive = [this](State& t, Kind kind, const std::string& release) {
            Writer w;
            w.kind = kind;
            w.release = release;
            w.faults = 0;
            t.writers.push_back(w);
            const int i = int(t.writers.size()) - 1;
            for (int guard = 0; guard < 40 && !t.writers[i].done; ++guard) step(t, i, 0);
        };
        drive(s, Kind::App, "");
        // Wherever a tool opened at the start, and after a committed first installation, a signed tool opens once the
        // app has recovered, with no other release: the committed one repairs itself.
        const auto rec = record_of(s, rules);
        if ((recoverable_before || !installed_before) && content(s, "app") != "L") {
            if (app_opens(s, rules).empty()) fail("recovery kept: no signed tool opens or can be put in place", s);
            if (rec && content(s, "exe") != rec->signed_tool) fail("recovery kept: the committed tool's bytes are gone", s);
        }
        const int tmp_before = s.tmp_count;
        drive(s, Kind::Update, "D9");
        drive(s, Kind::App, "");
        for (const auto& [n, c] : s.files) {
            const bool own_tmp = n.rfind("tmp:", 0) == 0 && n != "tmp:app" && std::stoi(n.substr(4)) >= tmp_before;
            const bool own = n == "exe" || n == "app" || n == "record" || n == "rec:D9" || own_tmp;
            if (!own) fail("orphan " + n + " after a clean update", s);
        }
        if (content(s, "exe") != "D9" || app_opens(s, rules) != "D9") fail("a clean update did not install D9", s);
    }

    void explore(const State& initial, bool installed_before) {
        std::set<std::string> seen;
        std::vector<State> stack{initial};
        while (!stack.empty()) {
            State s = std::move(stack.back());
            stack.pop_back();
            if (!seen.insert(s.key()).second) continue;
            check_state(s);
            bool any = false;
            for (int i = 0; i < int(s.writers.size()); ++i) {
                const Writer& w = s.writers[i];
                if (w.done) continue;
                any = true;
                const bool three = w.kind == Kind::Update && (w.pc == 5 || w.pc == 1);
                const int top = w.faults == 0 || w.kind == Kind::AppStart ? 0 : (three ? 3 : 2);
                for (int fault = 0; fault <= top; ++fault) {
                    State t = s;
                    if (!use_fault(t.writers[i], fault)) continue;
                    step(t, i, fault);
                    stack.push_back(std::move(t));
                }
            }
            for (int i = 0; i < int(s.writers.size()); ++i) {
                const Writer& w = s.writers[i];
                if (w.faults > 0 && w.helper && s.owner == i) {
                    for (int kind = 0; kind < (w.kind == Kind::App ? 1 : 2); ++kind) {
                        State t = s;
                        --t.writers[i].faults;
                        if (kind == 0) {
                            if (t.writers[i].kind == Kind::App && rules.app_renames_in_helper) {
                                helper_ends(t, i, false);
                                t.writers[i].done = true;
                                t.writers[i].session = false;
                            } else {
                                helper_ends(t, i, true);
                            }
                        } else {
                            helper_ends(t, i, rules.checked_wait);
                        }
                        stack.push_back(std::move(t));
                        any = true;
                    }
                }
            }
            if (s.deletion >= 0) {
                for (int fault = 0; fault <= 1; ++fault) {
                    State t = s;
                    deletion_step(t, fault);
                    stack.push_back(std::move(t));
                }
                any = true;
            }
            if (!any) check_end(s, installed_before);
        }
        states += int(seen.size());
    }
};

State installed(const std::string& tool, bool record) {
    State s;
    s.files["exe"] = tool;
    s.files["app"] = tool;
    if (record) {
        s.files["record"] = tool + "|L";
        s.files["rec:" + tool] = tool;
    }
    return s;
}

State not_replaced() {
    State s = installed("L", false);
    s.files["app"] = "D1";
    s.files["record"] = "D1|L";
    s.files["rec:D1"] = "D1";
    return s;
}

Writer writer(Kind kind, const std::string& release = {}, int faults = 1) {
    Writer w;
    w.kind = kind;
    w.release = release;
    w.faults = faults;
    return w;
}

struct Scenario {
    const char* name;
    State state;
    std::vector<Writer> writers;
    bool installed_before;
};

std::vector<Scenario> scenarios() {
    std::vector<Scenario> all;
    all.push_back({"two updates of a recorded installation", installed("D1", true),
                   {writer(Kind::Update, "D2"), writer(Kind::Update, "D3")}, true});
    all.push_back({"two updates of an installation from before records", installed("L", false),
                   {writer(Kind::Update, "D2"), writer(Kind::Update, "D3")}, true});
    all.push_back({"an update and the app's recovery", installed("D1", true),
                   {writer(Kind::Update, "D2"), writer(Kind::App)}, true});
    all.push_back({"an update from before records and the app", installed("L", false),
                   {writer(Kind::Update, "D2"), writer(Kind::App)}, true});
    all.push_back({"an update after a failed final write", not_replaced(), {writer(Kind::Update, "D2"), writer(Kind::App)},
                   true});
    all.push_back({"an update after a failed final write, with two faults", not_replaced(),
                   {writer(Kind::Update, "D2", 2)}, true});
    {
        State s = installed("F", false);
        s.files["app"] = "D1";
        all.push_back({"an update over unsigned bytes with no record", s, {writer(Kind::Update, "D2"), writer(Kind::App)},
                       true});
    }
    all.push_back({"an update and a removal", installed("D1", true), {writer(Kind::Update, "D2"), writer(Kind::Removal)},
                   true});
    {
        State s = installed("D1", true);
        s.files.erase("exe");
        s.files["tmp:9"] = "D1";
        all.push_back({"two apps", s, {writer(Kind::App), writer(Kind::App)}, true});
    }
    {
        State s = installed("D1", true);
        s.files.erase("exe");
        s.files["new"] = "D1";
        all.push_back({"the app starting during its recovery", s, {writer(Kind::AppStart)}, true});
    }
    {
        State s = installed("D1", true);
        s.files.erase("exe");
        s.files["new"] = "D1";
        all.push_back({"the app's recovery, then an update", s, {writer(Kind::App), writer(Kind::Update, "D2")}, true});
    }
    all.push_back({"two first installations", State{}, {writer(Kind::Fresh, "D1"), writer(Kind::Fresh, "D1")}, false});
    all.push_back({"a removal and a first installation", installed("D1", true),
                   {writer(Kind::Removal), writer(Kind::Fresh, "D3")}, true});
    all.push_back({"a removal and the app", installed("D1", true), {writer(Kind::Removal), writer(Kind::App)}, true});
    {
        State s = installed("F", false);
        s.files["app"] = "D1";
        s.files["record"] = "D1|none";
        s.files["new"] = "D1";
        all.push_back({"the app beside a tool the record does not name", s, {writer(Kind::App), writer(Kind::App)}, true});
    }
    {
        State s = installed("F", false);
        s.files["app"] = "D1";
        s.files["record"] = "D1|F|junk";
        all.push_back({"a record longer than its two lines", s, {writer(Kind::Update, "D2"), writer(Kind::App)}, true});
    }
    {
        State s = installed("F", false);
        s.files["app"] = "D1";
        s.files["record"] = "~D1|F";
        all.push_back({"a record with a byte-order mark", s, {writer(Kind::Update, "D2"), writer(Kind::App)}, true});
    }
    return all;
}

std::vector<std::string> check(const Rules& rules, const Scenario& sc, int* states = nullptr) {
    Model model;
    model.rules = rules;
    State s = sc.state;
    s.writers = sc.writers;
    model.recoverable_before = !app_opens(s, rules).empty();
    model.explore(s, sc.installed_before);
    if (states) *states += model.states;
    return model.violations;
}

constexpr const char* rule_names[] = {
    "writer holds a handle", "abandoned is busy", "checked wait", "app renames in its helper",
    "helper revalidates the decision", "one record read", "the callback stops the deletion",
    "the removal's helper waits for the deletion",
    "record needs its recovery copy", "replace an unrecorded tool", "no record before the commit",
    "stage a record when there is none", "a staged record needs its commit",
    "managed before recovery", "recovery before record", "strict record",
    "one raw record rule", "unpublished record hands nothing", "owner only retires", "fresh needs an empty folder",
    "fresh records before commit"};

bool* rule_switch(Rules& r, int i) {
    bool* all[] = {&r.writer_holds_a_handle, &r.abandoned_is_busy, &r.checked_wait, &r.app_renames_in_helper,
                   &r.helper_revalidates, &r.one_record_read, &r.stop_deletion,
                   &r.holder_waits_for_deletion,
                   &r.record_needs_recovery_copy, &r.replace_unrecorded, &r.no_record_before_commit,
                   &r.stage_unrecorded, &r.staged_needs_commit,
                   &r.managed_before_recovery, &r.recovery_before_record, &r.strict_record,
                   &r.one_raw_record_rule, &r.unpublished_record_hands_nothing, &r.owner_only_retires,
                   &r.fresh_needs_empty_folder, &r.fresh_records_before_commit};
    return all[i];
}

}  // namespace

class HandoffModelTests : public QObject {
    Q_OBJECT
private slots:
    void theDesignHolds_data() {
        QTest::addColumn<int>("index");
        const auto all = scenarios();
        for (int i = 0; i < int(all.size()); ++i) QTest::newRow(all[i].name) << i;
    }
    void theDesignHolds() {
        QFETCH(int, index);
        int states = 0;
        const auto violations = check(Rules{}, scenarios()[index], &states);
        for (const std::string& v : violations) qWarning("%s", v.c_str());
        QVERIFY2(violations.empty(), violations.empty() ? "" : violations.front().c_str());
        QVERIFY(states > 2);
    }
    void everyRuleIsNeeded_data() {
        QTest::addColumn<int>("rule");
        for (int i = 0; i < int(std::size(rule_names)); ++i) QTest::newRow(rule_names[i]) << i;
    }
    void everyRuleIsNeeded() {
        QFETCH(int, rule);
        Rules rules;
        *rule_switch(rules, rule) = false;
        std::string caught;
        for (const Scenario& sc : scenarios()) {
            if (!check(Rules{}, sc).empty()) continue;
            const auto violations = check(rules, sc);
            if (!violations.empty()) {
                caught = std::string(sc.name) + ": " + violations.front().substr(0, violations.front().find("  @"));
                break;
            }
        }
        qInfo("%s", caught.c_str());
        QVERIFY2(!caught.empty(), "no scenario fails without this rule");
    }
};

QTEST_GUILESS_MAIN(HandoffModelTests)
#include "handoff_model_tests.moc"
