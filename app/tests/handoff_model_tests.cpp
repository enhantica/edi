// SPDX-License-Identifier: BSD-3-Clause
// A model check of the Windows Maintenance Tool handoff, edi ADR-0109 decision 9. Each step of the decision's table
// is one operation below, named after its row, and each of the decision's rules is a switch in `Rules`. Every
// interleaving of two writers is explored, and each writer may suffer one fault after any operation: the operation
// fails, the writer's process is killed, or the helper that holds its mutex is killed; at the update's check of its
// staged copy the copy may also be lost, with or without a working retry. The invariants, checked in every state:
//   one writer      no two writers change the installation at the same time, the Framework's deferred deletion
//                   included;
//   verified only   the app opens no tool but a signed one a valid record names, and renames nothing else;
//   recovery kept   a run that ends without success leaves the last committed recovery inputs as they were; once
//                   every writer has ended, the app's recovery leaves the committed tool in place whenever a tool
//                   opened at the start, and the app reports the installation as managed;
//   no orphans      a later clean update leaves only its own files, and a whole removal leaves nothing of the
//                   installation it removed.
// `everyRuleIsNeeded` turns each rule off in turn and requires some scenario to fail without it. The model is the
// table, not the scripts: tools/installer/maintenancescript.qs, Installer.qs and app/src/desktop_updates.cpp follow
// it step by step.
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

// The decision's rules. Each is on in the design; everyRuleIsNeeded turns them off one at a time.
struct Rules {
    bool writer_holds_a_handle = true;    // the helper gives its writer a handle, so a killed helper leaves it abandoned
    bool abandoned_is_busy = true;        // an abandoned mutex is never taken
    bool viable_record_only = true;       // 5b publishes a record only with a way to its tool, and retires the last
                                          // update's inputs only with this one's recovery copy
    bool signed_bootstrap = true;         // a record for a tool from before records only for a signed one, before commit
    bool removal_holds_deletion = true;   // a removal owns the installation until the deferred deletion has ended
    // The app's undoing rename also waits for its claim, and an update also needs `components.xml`: both stay in the
    // code, but neither is a rule here. The first follows from writer_holds_a_handle (a killed claim leaves the mutex
    // abandoned while the app runs); the second guards the Framework's own registration, which no invariant covers.
    bool managed_before_recovery = true;  // the app reports availability before its recovery runs
    bool recovery_before_record = true;   // the recovery copy, then the record, then the last update's inputs go
    bool strict_record = true;            // a record vouches only as a whole: a digest line, then a digest or "none"
    bool app_moves_only_previous = true;  // the app moves aside only the tool the record names as the replaced one
    bool unpublished_record_hands_nothing = true;  // a record that cannot be published registers no candidate
    bool owner_only_retires = true;       // a run that did not take the installation retires nothing
    bool fresh_needs_empty_folder = true; // a first installation finds no installation in the folder
    bool fresh_records_before_commit = true;
};

enum class Kind { Update, Fresh, App, Removal, AppStart };
enum class Lock { Free, Owned, Abandoned };

struct Writer {
    Kind kind = Kind::Update;
    std::string release;
    int pc = 0;
    bool done = false;
    bool helper = false;   // its helper runs and owns the mutex
    bool handle = false;   // its own process holds a handle to the mutex
    bool faulted = false;
    bool session = false;  // took the installation and has not let go
    bool rolling_back = false;
    std::string registered;
    std::string token;
    std::string source;
    bool aside = false;
    bool wrote = false;
    bool placed = false;  // 5b placed this update's recovery copy
    bool exe_seen = false;
    bool managed = false;
    std::string inputs;  // the recovery inputs when it took the installation
};

struct State {
    std::map<std::string, std::string> files;
    bool folder = true;
    Lock lock = Lock::Free;
    int owner = -1;
    std::vector<Writer> writers;
    int tmp_count = 0;
    int deletion = -1;                    // the deferred deletion's step, -1 when none runs
    bool deletion_handle = false;         // the deferred deletion's process holds a handle to the mutex
    std::set<std::string> removed_files;  // what the removed installation left for the deferred deletion
    std::string key() const {
        std::string k;
        for (const auto& [name, c] : files) k += name + "=" + c + ";";
        k += (folder ? "F" : "f") + std::to_string(int(lock)) + ":" + std::to_string(owner) + ":" +
             std::to_string(tmp_count) + ":" + std::to_string(deletion) + (deletion_handle ? "D" : "");
        for (const auto& n : removed_files) k += "~" + n;
        for (const Writer& w : writers)
            k += "|" + std::to_string(int(w.kind)) + std::to_string(w.pc) + (w.done ? "d" : "") + (w.helper ? "h" : "") +
                 (w.handle ? "H" : "") + (w.faulted ? "f" : "") + (w.session ? "s" : "") +
                 (w.rolling_back ? "r" : "") + (w.wrote ? "w" : "") + (w.placed ? "p" : "") +
                 (w.exe_seen ? "e" : "") + (w.managed ? "m" : "") + w.registered + "/" + w.source +
                 (w.aside ? "a" : "") + "/" + w.inputs;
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

// The record's one validity rule: "<signed tool>|<previous or none>", nothing more. A lax reader takes the first two
// fields of anything with a bar, as a reader of a prefix of the file does.
std::optional<Record> record_of(const State& s, const Rules& r) {
    const std::string text = content(s, "record");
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
    return n == "A" || n == "part" || n.rfind("B:", 0) == 0 || n == "repair" || n == "recpart";
}
bool is_recovery_input(const std::string& n) {
    return n == "record" || n == "new" || n.rfind("tmp:", 0) == 0 || n.rfind("rec:", 0) == 0;
}
bool is_recovery_copy(const std::string& n) { return n.rfind("rec:", 0) == 0; }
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

    // The mutex (decision 9, ownership). The helper owns it; with the rule it gives its writer a handle too, so a
    // killed helper leaves it abandoned while the writer runs, and an abandoned one is busy. Without that handle the
    // helper's death destroys the mutex, and the next asker makes a fresh one.
    bool acquire(State& s, int i) {
        if (s.lock == Lock::Owned) return false;
        if (s.lock == Lock::Abandoned && rules.abandoned_is_busy) return false;
        Writer& w = s.writers[i];
        s.lock = Lock::Owned;
        s.owner = i;
        w.helper = true;
        w.handle = rules.writer_holds_a_handle;
        w.session = true;
        w.inputs = recovery_inputs(s);
        return true;
    }
    // The writer's process ends; its helper then lets go, a removal's only once the deferred deletion has ended.
    void end_process(State& s, int i) {
        Writer& w = s.writers[i];
        w.done = true;
        w.handle = false;
        if (w.kind == Kind::Removal && rules.removal_holds_deletion && s.deletion >= 0 && w.helper) return;
        let_go(s, i);
    }
    void let_go(State& s, int i) {
        Writer& w = s.writers[i];
        if (s.owner == i && (s.lock == Lock::Owned || (!w.handle && !s.deletion_handle))) {
            s.lock = Lock::Free;  // let go, or the last handle closed and the mutex is gone
            s.owner = -1;
        }
        w.helper = false;
        w.session = false;
    }
    void kill_helper(State& s, int i) {
        Writer& w = s.writers[i];
        w.helper = false;
        if (s.owner != i) return;
        if (w.handle || (w.kind == Kind::Removal && s.deletion_handle)) {
            s.lock = Lock::Abandoned;
        } else {
            s.lock = Lock::Free;
            s.owner = -1;
        }
    }
    static bool owns(const State& s, int i) { return s.writers[i].session; }

    void one_writer(const State& s, int i) {
        for (int j = 0; j < int(s.writers.size()); ++j)
            if (j != i && s.writers[j].session && !s.writers[j].done) fail("two writers at once", s);
        if (s.deletion >= 0) fail("a writer works during the deferred deletion", s);
    }

    void step(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        if (fault == 2) {
            if (w.pc == 2 && (w.kind == Kind::Update || w.kind == Kind::Fresh) && !w.rolling_back) s.files["A"] = "X";
            if (w.kind == Kind::Update && w.pc == 9 && s.files.count(w.registered)) s.files["new"] = "X";
            if (w.kind == Kind::Update && (w.rolling_back || w.pc < 4)) check_inputs_kept(s, i);
            end_process(s, i);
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
        if (w.session && recovery_inputs(s) != w.inputs) {
            // a pre-commit record for a tool from before records is the one change allowed: it names the tool in place
            const auto rec = record_of(s, Rules{});
            if (!(w.inputs.find("record=") == std::string::npos && rec && rec->signed_tool == content(s, "exe") &&
                  rec->previous == "none"))
                fail("a run that did not succeed changed the last recovery inputs", s);
        }
    }

    // Step 6.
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
            erase_if(s, is_run_file);
            if (w.kind == Kind::Fresh && rules.fresh_records_before_commit && owns(s, i)) s.files.erase("record");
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
        case 0:  // 1. takes the installation
            if (!acquire(s, i)) return busy(w);
            w.token = std::to_string(i);
            w.pc = 1;
            return;
        case 1:  // 1. the installation is still there; the strict retire command
            if (fault == 1 || !s.files.count("app")) {
                let_go(s, i);
                return busy(w);
            }
            one_writer(s, i);
            erase_if(s, is_run_file);
            if (!rules.signed_bootstrap && !s.files.count("record") && s.files.count("exe"))
                s.files["record"] = s.files["exe"] + "|none";  // any tool in place, signed or not
            w.pc = 2;
            return;
        case 2:  // 3. unpack
            one_writer(s, i);
            s.files["A"] = fault == 1 ? "X" : R;
            if (fault == 1) return start_rollback(w);
            w.pc = 3;
            return;
        case 3:  // 4. the check publishes B; an installation from before records gets a record of its own tool, only
                 // when that is signed as the new one is
            if (fault == 1 || content(s, "A") != R) return start_rollback(w);
            one_writer(s, i);
            s.files["B:" + w.token] = R;
            w.registered = "B:" + w.token;
            if (rules.signed_bootstrap && !s.files.count("record") && is_signed(content(s, "exe")))
                s.files["record"] = content(s, "exe") + "|none";
            w.pc = 4;
            return;
        case 4:  // commit
            if (fault == 1) return start_rollback(w);
            one_writer(s, i);
            s.files["app"] = R;
            w.pc = 5;
            return;
        case 5:  // 5b. the staged copy is checked; one lost (fault 1 or 3) is replaced by a retry that works (1) or not (3)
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
        case 6:  // 5b. A becomes the recovery copy, named by its digest
            one_writer(s, i);
            if (content(s, "A") == R && fault != 1) {
                if (!rules.recovery_before_record) erase_if(s, is_recovery_copy);
                s.files["rec:" + R] = R;
                w.placed = true;
            }
            s.files.erase("A");
            w.pc = 7;
            return;
        case 7: {  // 5b. the record, only with a way to its tool
            one_writer(s, i);
            const bool viable = w.placed || content(s, w.registered) == R;
            if (rules.viable_record_only && !viable) {
                w.registered = "none";
                w.pc = 9;
                return;
            }
            const auto old = record_of(s, rules);
            const std::string exe = content(s, "exe");
            const std::string previous = old && (exe == old->signed_tool || exe == old->previous) ? exe : "none";
            s.files["recpart"] = R + "|" + previous;
            if (fault == 1) {  // the move fails: the last record stays
                if (rules.unpublished_record_hands_nothing) w.registered = "none";
                w.pc = 9;
                return;
            }
            s.files["record"] = s.files["recpart"];
            s.files.erase("recpart");
            w.pc = 8;
            return;
        }
        case 8:  // 5b. the last update's inputs go, only once this one's recovery copy is in place
            one_writer(s, i);
            if (w.placed || !rules.viable_record_only) {
                for (auto it = s.files.begin(); it != s.files.end();) {
                    const std::string& n = it->first;
                    const bool stale =
                        n == "new" || n.rfind("tmp:", 0) == 0 || (is_recovery_copy(n) && n != "rec:" + R);
                    it = stale ? s.files.erase(it) : std::next(it);
                }
            }
            w.pc = 9;
            return;
        case 9:  // 5c
            one_writer(s, i);
            if (w.registered != "none" && s.files.count(w.registered) && fault != 1) {
                s.files["new"] = s.files[w.registered];
                s.files.erase(w.registered);
                w.wrote = true;
            }
            w.pc = w.wrote ? 10 : 12;
            return;
        case 10:  // 5d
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
                let_go(s, i);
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
        case 4:  // commit and 5a
            one_writer(s, i);
            s.files["app"] = R;
            s.files["exe"] = (fault == 1 || !s.files.count(w.registered)) ? "F" : s.files[w.registered];
            s.files.erase(w.registered);
            w.pc = 5;
            return;
        case 5:  // 5a'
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

    // What the app's recovery puts back, and whether the tool in place moves aside first; empty when nothing.
    std::string recovery_source(const State& s, bool& aside) const {
        aside = false;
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
        if (rules.app_moves_only_previous ? (P != "none" && P != D && exe == P) : exe != D) {
            aside = true;
            if (content(s, "new") == D) return "new";
            if (content(s, "rec:" + D) == D) return "rec:" + D;
        }
        return {};
    }

    void app(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        switch (w.pc) {
        case 0:
            if (!s.files.count("app") || !acquire(s, i)) {
                w.done = true;
                return;
            }
            w.pc = 1;
            return;
        case 1:
            w.source = recovery_source(s, w.aside);
            w.pc = w.source.empty() ? 4 : (w.aside ? 2 : 3);
            return;
        case 2: {
            if (fault == 1 || !w.helper) return end_process(s, i);
            one_writer(s, i);
            const auto rec = record_of(s, Rules{});
            if (!rec || content(s, "exe") != rec->previous) fail("the app moves aside a tool the record does not name", s);
            s.files["tmp:app"] = s.files["exe"];
            s.files.erase("exe");
            w.pc = 3;
            return;
        }
        case 3:
            if (fault == 1 || !w.helper) {  // undo the first rename, only while the claim holds
                if (w.aside && !s.files.count("exe") && w.helper) {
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
            s.files["exe"] = s.files[w.source];
            s.files.erase(w.source);
            w.pc = 4;
            return;
        case 4:
            return end_process(s, i);
        }
    }

    // The app at start: whether the installation is managed (a tool in place, or one to put back), read once, and its
    // recovery worker, which runs as an App writer of its own.
    void app_start(State& s, int i) {
        Writer& w = s.writers[i];
        const auto kept = [&] {
            bool aside = false;
            return !recovery_source(s, aside).empty();
        };
        switch (w.pc) {
        case 0:  // without the rule the worker starts first
            if (!rules.managed_before_recovery) start_worker(s);
            s.writers[i].exe_seen = s.files.count("exe") > 0;
            s.writers[i].pc = 1;
            return;
        case 1:
            w.managed = w.exe_seen || kept();
            w.pc = 2;
            w.done = true;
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
    // there. After its process ends the Framework's deferred deletion runs: it deletes the tool by name until it finds
    // none, then checks the folder is empty, then deletes it.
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
        case 2:
            one_writer(s, i);
            for (auto it = s.files.begin(); it != s.files.end();) it = it->first != "exe" ? s.files.erase(it) : std::next(it);
            w.pc = 3;
            return;
        case 3:
            s.removed_files.clear();
            for (const auto& [n, c] : s.files) s.removed_files.insert(n + "=" + c);
            s.deletion = 0;
            // the helper gives the deferred deletion's process a handle too, so its own death leaves the mutex
            // abandoned until that process has ended
            s.deletion_handle = rules.removal_holds_deletion && rules.writer_holds_a_handle;
            end_process(s, i);
            return;
        }
    }
    void deletion_step(State& s) {
        const auto removed = [&](const std::string& n) { return s.removed_files.count(n + "=" + content(s, n)) > 0; };
        switch (s.deletion) {
        case 0:  // delete the tool by name, again until it is not there
            if (s.files.count("exe")) {
                if (!removed("exe")) fail("the deferred deletion deletes a tool it did not remove", s);
                s.files.erase("exe");
            } else {
                s.deletion = 1;
            }
            return;
        case 1:  // is the folder empty?
            s.deletion = s.files.empty() ? 2 : 3;
            return;
        case 2:  // delete it, with whatever is in it by now
            for (const auto& [n, c] : s.files)
                if (!removed(n)) fail("the deferred deletion deletes another installation's " + n, s);
            s.files.clear();
            s.folder = false;
            s.deletion = 3;
            return;
        case 3:  // it has ended; its handle closes, and a removal that held on lets go
            s.deletion = -1;
            s.deletion_handle = false;
            for (int j = 0; j < int(s.writers.size()); ++j)
                if (s.writers[j].kind == Kind::Removal && s.owner == j) let_go(s, j);
            return;
        }
    }

    void check_state(const State& s) {
        const std::string opens = app_opens(s, rules);
        if (!opens.empty() && !is_signed(opens)) fail("the app opens an unsigned tool " + opens, s);
    }

    void check_end(State s, bool installed_before) {
        bool removal_ran = false, removal_whole = false;
        for (const Writer& w : s.writers) {
            if (w.kind == Kind::Removal && w.pc == 3) {
                removal_ran = true;
                removal_whole |= !w.faulted;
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
        s.writers.clear();
        const auto drive = [this](State& t, Kind kind, const std::string& release) {
            Writer w;
            w.kind = kind;
            w.release = release;
            t.writers.push_back(w);
            const int i = int(t.writers.size()) - 1;
            for (int guard = 0; guard < 40 && !t.writers[i].done; ++guard) step(t, i, 0);
        };
        drive(s, Kind::App, "");
        if (recoverable_before || !installed_before) {
            if (app_opens(s, rules).empty()) fail("recovery kept: no signed tool opens or can be put in place", s);
            const auto rec = record_of(s, rules);
            if (rec && content(s, "app") != "L" && content(s, "exe") != rec->signed_tool)
                fail("recovery kept: the committed tool's bytes are gone", s);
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
                const int faults =
                    w.faulted || w.kind == Kind::AppStart ? 0 : (w.kind == Kind::Update && w.pc == 5 ? 3 : 2);
                for (int fault = 0; fault <= faults; ++fault) {
                    State t = s;
                    if (fault) t.writers[i].faulted = true;
                    step(t, i, fault);
                    stack.push_back(std::move(t));
                }
            }
            for (int i = 0; i < int(s.writers.size()); ++i) {  // a helper is killed, its writer running or not
                const Writer& w = s.writers[i];
                if (!w.faulted && w.helper && s.owner == i) {
                    State t = s;
                    t.writers[i].faulted = true;
                    kill_helper(t, i);
                    stack.push_back(std::move(t));
                    any = true;
                }
            }
            if (s.deletion >= 0) {
                State t = s;
                deletion_step(t);
                stack.push_back(std::move(t));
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

Writer writer(Kind kind, const std::string& release = {}) {
    Writer w;
    w.kind = kind;
    w.release = release;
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
    {
        // A record lost and the Framework's own bytes in place: no update vouches for them.
        State s = installed("F", false);
        s.files["app"] = "D1";
        all.push_back({"an update over unsigned bytes with no record", s, {writer(Kind::Update, "D2")}, true});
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
        // The tool aside after a stopped rename, its .new in place to go: the app starts while its recovery runs.
        State s = installed("D1", true);
        s.files.erase("exe");
        s.files["new"] = "D1";
        all.push_back({"the app starting during its recovery", s, {writer(Kind::AppStart)}, true});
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
        // A digest line, then the installed tool, then more: a reader of the whole record takes it as no record.
        State s = installed("F", false);
        s.files["app"] = "D1";
        s.files["record"] = "D1|F|junk";
        all.push_back({"a record longer than its two lines", s, {writer(Kind::Update, "D2"), writer(Kind::App)}, true});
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
    "writer holds a handle", "abandoned is busy", "viable record only", "signed bootstrap",
    "removal holds the deletion", "managed before recovery", "recovery before record", "strict record",
    "app moves only the previous tool", "unpublished record hands nothing", "owner only retires",
    "fresh needs an empty folder", "fresh records before commit"};

bool* rule_switch(Rules& r, int i) {
    bool* all[] = {&r.writer_holds_a_handle, &r.abandoned_is_busy, &r.viable_record_only, &r.signed_bootstrap,
                   &r.removal_holds_deletion, &r.managed_before_recovery, &r.recovery_before_record,
                   &r.strict_record, &r.app_moves_only_previous, &r.unpublished_record_hands_nothing,
                   &r.owner_only_retires, &r.fresh_needs_empty_folder, &r.fresh_records_before_commit};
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
            if (!check(Rules{}, sc).empty()) continue;  // only scenarios the design passes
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
