// SPDX-License-Identifier: BSD-3-Clause
// A model check of the Windows Maintenance Tool handoff, edi ADR-0109 decision 9. Each step of the decision's table
// is one operation below, named after its row. Every interleaving of two writers is explored: two updates, an update
// and the app's recovery, an update and a removal, two apps, two first installations, a removal and the app. Each
// writer may suffer one fault after any operation: the operation fails, the writer's process is killed, or the helper
// that holds its mutex is killed. The invariants are checked in every state reached:
//   one writer      no two writers work on the installation at the same time;
//   verified only   the app opens no tool but a signed one its record names;
//   recovery kept   once every writer has ended, the app can open a signed tool or put one in place;
//   no orphans      a later clean update leaves only its own files.
// The model is the table, not the scripts: tools/installer/maintenancescript.qs, Installer.qs and
// app/src/desktop_updates.cpp follow it step by step.
#include <QtTest/QtTest>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace {

// File contents: signed tools, the Framework's own bytes, and a partial or wrong file.
const std::set<std::string> signed_tools{"L", "D1", "D2", "D3", "D9"};

enum class Kind { Update, Fresh, App, Removal };
enum class Lock { Free, Owned, Abandoned };

struct Writer {
    Kind kind = Kind::Update;
    std::string release;  // the signed tool the run ships
    int pc = 0;
    bool done = false;     // ended, whatever way
    bool holder = false;   // its helper owns the mutex
    bool faulted = false;  // its one fault is spent
    bool session = false;  // took the installation and has not ended
    bool committed = false;
    bool rolling_back = false;
    bool legacy = false;
    std::string registered;  // the file the Framework writes the tool from as it quits
    std::string token;
    std::string source;  // the app's recovery file
    bool aside = false;
    bool wrote = false;  // this run's final write made the .new
};

struct State {
    std::map<std::string, std::string> files;  // name in the installation folder -> content
    bool folder = true;
    Lock lock = Lock::Free;
    int owner = -1;
    std::vector<Writer> writers;
    int tmp_count = 0;
    bool vbs_pending = false;
    std::string key() const {
        std::string k;
        for (const auto& [name, content] : files) k += name + "=" + content + ";";
        k += folder ? "F" : "f";
        k += std::to_string(int(lock)) + ":" + std::to_string(owner) + ":" + std::to_string(tmp_count) +
             (vbs_pending ? "v" : "");
        for (const Writer& w : writers)
            k += "|" + std::to_string(w.pc) + (w.done ? "d" : "") + (w.holder ? "h" : "") + (w.faulted ? "f" : "") +
                 (w.session ? "s" : "") + (w.committed ? "c" : "") + (w.rolling_back ? "r" : "") +
                 (w.legacy ? "l" : "") + (w.wrote ? "w" : "") + w.registered + "/" + w.source + (w.aside ? "a" : "");
        return k;
    }
};

struct Record {
    std::string signed_tool;
    std::string previous;  // "none" when there is none
};

// The record's one validity rule, the same in the scripts and the app: two lines, a signed tool's digest and then a
// digest or "none". Contents stand for digests here.
std::optional<Record> record_of(const State& s) {
    const auto it = s.files.find("record");
    if (it == s.files.end()) return std::nullopt;
    const auto bar = it->second.find('|');
    if (bar == std::string::npos) return std::nullopt;
    Record r{it->second.substr(0, bar), it->second.substr(bar + 1)};
    if (!signed_tools.count(r.signed_tool) || r.previous.empty()) return std::nullopt;
    return r;
}

std::string content(const State& s, const std::string& name) {
    const auto it = s.files.find(name);
    return it == s.files.end() ? std::string() : it->second;
}

// What the app opens: the tool in place when the record names it (decision 9, opening the tool).
std::string app_opens(const State& s) {
    if (content(s, "app") == "L") return content(s, "exe");  // the app from before records opens the tool in place
    const auto r = record_of(s);
    const std::string exe = content(s, "exe");
    if (!r || exe.empty()) return {};
    return exe == r->signed_tool || (r->previous != "none" && exe == r->previous) ? exe : std::string();
}

bool is_run_file(const std::string& name) {
    return name == "A" || name == "part" || name.rfind("B:", 0) == 0 || name == "repair" || name == "recpart";
}

void erase_if(State& s, bool (*match)(const std::string&)) {
    for (auto it = s.files.begin(); it != s.files.end();) it = match(it->first) ? s.files.erase(it) : std::next(it);
}

struct Model {
    std::vector<std::string> violations;
    void fail(const std::string& what, const State& s) {
        if (violations.size() < 20) violations.push_back(what + "  @ " + s.key());
    }

    // The mutex (decision 9, ownership). A free mutex is taken; an owned one is busy; an abandoned one, left by a
    // killed helper, is taken only when no other writer's process still runs, else the asker ends without letting
    // go, so it stays abandoned.
    static bool acquire(State& s, int i) {
        Writer& w = s.writers[i];
        if (s.lock == Lock::Owned) return false;
        if (s.lock == Lock::Abandoned) {
            for (int j = 0; j < int(s.writers.size()); ++j)
                if (j != i && !s.writers[j].done) return false;
        }
        s.lock = Lock::Owned;
        s.owner = i;
        w.holder = true;
        w.session = true;
        return true;
    }
    static void release(State& s, int i) {
        Writer& w = s.writers[i];
        if (w.holder && s.owner == i) {
            s.lock = Lock::Free;
            s.owner = -1;
        }
        w.holder = false;
        w.session = false;
        w.done = true;
    }
    // Whether the writer took the installation and has not ended. Its steps need nothing more: a killed helper leaves
    // the mutex abandoned, which no other writer takes while this writer's process runs.
    static bool owns(const State& s, int i) { return s.writers[i].session; }

    // One writer: a writer about to change the installation is the only one in a session.
    void one_writer(const State& s, int i) {
        for (int j = 0; j < int(s.writers.size()); ++j)
            if (j != i && s.writers[j].session && !s.writers[j].done) fail("two writers at once", s);
    }

    // The operations. `fault` is 0 (none), 1 (the operation fails) or 2 (the process is killed during it).
    void step(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        if (fault == 2) {  // killed: its helper sees the process end and lets go; files stay as they are
            if (w.pc == 2 && w.kind != Kind::App && w.kind != Kind::Removal && !w.rolling_back) s.files["A"] = "X";
            if (w.kind == Kind::Update && w.pc == 9 && !w.registered.empty() && s.files.count(w.registered))
                s.files["new"] = "X";
            release(s, i);
            return;
        }
        switch (w.kind) {
        case Kind::Update: update(s, i, fault); break;
        case Kind::Fresh: fresh(s, i, fault); break;
        case Kind::App: app(s, i, fault); break;
        case Kind::Removal: removal(s, i, fault); break;
        }
    }

    // Step 6: a run that did not succeed retires its own files, only as the owner.
    void roll_back(State& s, int i) {
        Writer& w = s.writers[i];
        if (w.pc == 100) {  // the Framework's undo of the unpack
            one_writer(s, i);
            s.files.erase("A");
            w.pc = 101;
        } else if (w.pc == 101) {
            if (owns(s, i)) {
                one_writer(s, i);
                erase_if(s, is_run_file);
                if (w.kind == Kind::Fresh) s.files.erase("record");  // a first installation's record goes with it
            }
            release(s, i);
        }
    }
    void start_rollback(Writer& w) {
        w.rolling_back = true;
        w.pc = 100;
    }

    void update(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        const std::string& R = w.release;
        if (w.rolling_back) return roll_back(s, i);
        switch (w.pc) {
        case 0:  // 1. takes the installation; a busy run still ends as a failed one (step 6)
            if (!acquire(s, i)) {
                w.rolling_back = true;
                w.pc = 101;
                return;
            }
            w.token = std::to_string(i);
            w.pc = 1;
            return;
        case 1:  // 1. the installation is still there; the strict retire command; the recovery inputs stay. An
                 // installation from before records gets a record of its own tool, so it is never without one
            if (!owns(s, i) || fault == 1 || !s.files.count("app")) return release(s, i);
            one_writer(s, i);
            erase_if(s, is_run_file);
            if (!s.files.count("record") && s.files.count("exe")) s.files["record"] = s.files["exe"] + "|none";
            w.pc = 2;
            return;
        case 2:  // 3. the Framework unpacks A
            one_writer(s, i);
            s.files["A"] = fault == 1 ? "X" : R;
            if (fault == 1) return start_rollback(w);
            w.pc = 3;
            return;
        case 3:  // 4. the check publishes B
            if (!owns(s, i) || fault == 1 || content(s, "A") != R) {
                if (fault == 1 && owns(s, i)) s.files["part"] = "X";
                return start_rollback(w);
            }
            one_writer(s, i);
            s.files["part"] = R;
            s.files.erase("part");
            s.files["B:" + w.token] = R;
            w.registered = "B:" + w.token;
            w.pc = 4;
            return;
        case 4:  // the Framework commits the components
            if (fault == 1) return start_rollback(w);
            one_writer(s, i);
            s.files["app"] = R;
            w.committed = true;
            w.pc = 5;
            return;
        case 5:  // 5b. the registered copy is the signed tool, or a fresh one is published
            if (!owns(s, i)) {
                w.registered = "none";
                w.pc = 9;
                return;
            }
            one_writer(s, i);
            if (content(s, w.registered) != R) {
                s.files.erase(w.registered);
                w.registered = "none";
                s.files["A"] = fault == 1 ? "X" : R;
                if (content(s, "A") == R) {
                    w.registered = "B:" + w.token + "b";
                    s.files[w.registered] = R;
                }
            }
            w.pc = 6;
            return;
        case 6:  // 5b. A becomes this update's recovery copy, named by its digest
            if (!owns(s, i)) {
                w.registered = "none";
                w.pc = 9;
                return;
            }
            one_writer(s, i);
            if (content(s, "A") == R && fault != 1) s.files["rec:" + R] = R;
            s.files.erase("A");
            w.pc = 7;
            return;
        case 7: {  // 5b. the record, whole, naming the recovery copy; the previous tool only if the last record does
            if (!owns(s, i)) {
                w.registered = "none";
                w.pc = 9;
                return;
            }
            one_writer(s, i);
            const auto old = record_of(s);
            const std::string exe = content(s, "exe");
            std::string previous = "none";
            if (old && (exe == old->signed_tool || exe == old->previous)) previous = exe;
            s.files["recpart"] = R + "|" + previous;
            if (fault == 1) {  // the move fails: the old record stays, and the Framework keeps the old tool
                w.registered = "none";
                w.pc = 9;
                return;
            }
            s.files["record"] = s.files["recpart"];
            s.files.erase("recpart");
            w.pc = 8;
            return;
        }
        case 8:  // 5b. what the last record named goes, now that this one is published
            if (!owns(s, i)) {
                w.pc = 9;
                return;
            }
            one_writer(s, i);
            for (auto it = s.files.begin(); it != s.files.end();) {
                const std::string& n = it->first;
                const bool stale = n == "new" || n.rfind("tmp:", 0) == 0 || (n.rfind("rec:", 0) == 0 && n != "rec:" + R);
                it = stale ? s.files.erase(it) : std::next(it);
            }
            w.pc = 9;
            return;
        case 9:  // 5c. the final write, as the tool quits
            one_writer(s, i);
            if (w.registered != "none" && s.files.count(w.registered) && fault != 1) {
                s.files["new"] = s.files[w.registered];
                s.files.erase(w.registered);
                w.wrote = true;
            }
            w.pc = w.wrote ? 10 : 12;
            return;
        case 10:  // 5d. the running tool moves aside
            one_writer(s, i);
            if (fault == 1) {
                w.pc = 12;
                return;
            }
            if (s.files.count("exe")) s.files["tmp:" + std::to_string(s.tmp_count++)] = s.files["exe"];
            s.files.erase("exe");
            w.pc = 11;
            return;
        case 11:  // 5d. the new tool goes into place
            one_writer(s, i);
            if (fault != 1 && s.files.count("new")) {
                s.files["exe"] = s.files["new"];
                s.files.erase("new");
            }
            w.pc = 12;
            return;
        case 12:
            return release(s, i);
        }
    }

    void fresh(State& s, int i, int fault) {
        Writer& w = s.writers[i];
        const std::string& R = w.release;
        if (w.rolling_back) return roll_back(s, i);
        switch (w.pc) {
        case 0:
            if (!acquire(s, i)) {  // the Framework's rollback leaves the folder: RemoveTargetDir is off
                w.rolling_back = true;
                w.pc = 101;
                return;
            }
            w.token = "f" + std::to_string(i);
            w.pc = 1;
            return;
        case 1:  // 1. once it owns the folder, a first installation finds no installation in it, which another
                 // installer may have finished since this one's folder page
            if (!owns(s, i) || fault == 1 || s.files.count("app") || s.files.count("exe")) {
                w.session = false;
                w.rolling_back = true;
                w.pc = 101;
                if (s.owner == i) {
                    s.lock = Lock::Free;
                    s.owner = -1;
                }
                w.holder = false;
                return;
            }
            one_writer(s, i);
            erase_if(s, is_run_file);
            w.pc = 2;
            return;
        case 2:
            one_writer(s, i);
            s.files["A"] = fault == 1 ? "X" : R;
            if (fault == 1) return start_rollback(w);
            w.pc = 3;
            return;
        case 3:  // 4. the check publishes B, and a first installation's record, before the commit
            if (!owns(s, i) || fault == 1 || content(s, "A") != R) return start_rollback(w);
            one_writer(s, i);
            s.files["B:" + w.token] = R;
            w.registered = "B:" + w.token;
            s.files["record"] = R + "|none";
            w.pc = 4;
            return;
        case 4:  // commit, and 5a: the Framework writes the tool from B, or from its own bytes when that fails
            one_writer(s, i);
            s.files["app"] = R;
            s.files["exe"] = (fault == 1 || !s.files.count(w.registered)) ? "F" : s.files[w.registered];
            s.files.erase(w.registered);
            w.committed = true;
            w.pc = 5;
            return;
        case 5:  // 5a'. repair from A, whole, only as the owner
            if (!owns(s, i)) return release(s, i);
            one_writer(s, i);
            if (content(s, "exe") != R && content(s, "A") == R && fault != 1) s.files["exe"] = R;
            w.pc = 6;
            return;
        case 6:  // 5a'. A goes
            if (!owns(s, i)) return release(s, i);
            one_writer(s, i);
            s.files.erase("A");
            w.pc = 7;
            return;
        case 7:
            return release(s, i);
        }
    }

    // The app's recovery (5c, 5d), as the owner; each rename only while its helper still holds the mutex.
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
        case 1: {
            const auto r = record_of(s);
            const std::string exe = content(s, "exe");
            w.source.clear();
            if (r) {
                const std::string D = r->signed_tool, P = r->previous;
                std::vector<std::string> aside;
                for (const auto& [n, c] : s.files)
                    if (n.rfind("tmp:", 0) == 0) aside.push_back(n);
                const auto first = [&](const std::string& digest) {
                    for (const auto& n : aside)
                        if (content(s, n) == digest) return n;
                    return std::string();
                };
                if (exe.empty()) {
                    if (content(s, "new") == D) w.source = "new";
                    else if (!first(D).empty()) w.source = first(D);
                    else if (content(s, "rec:" + D) == D) w.source = "rec:" + D;
                    else if (P != "none" && !first(P).empty()) w.source = first(P);
                    w.aside = false;
                } else if (P != "none" && P != D && exe == P) {
                    if (content(s, "new") == D) w.source = "new";
                    else if (content(s, "rec:" + D) == D) w.source = "rec:" + D;
                    w.aside = true;
                }
            }
            w.pc = w.source.empty() ? 4 : (w.aside ? 2 : 3);
            return;
        }
        case 2: {
            if (!owns(s, i) || fault == 1) return release(s, i);
            one_writer(s, i);
            const auto r = record_of(s);
            if (!r || content(s, "exe") != r->previous) fail("the app moves aside a tool the record does not name", s);
            s.files["tmp:app"] = s.files["exe"];
            s.files.erase("exe");
            w.pc = 3;
            return;
        }
        case 3:
            if (!owns(s, i) || fault == 1) {  // put the moved tool back when the second rename cannot happen
                if (w.aside && owns(s, i) && !s.files.count("exe")) {
                    s.files["exe"] = s.files["tmp:app"];
                    s.files.erase("tmp:app");
                }
                return release(s, i);
            }
            one_writer(s, i);
            if (const auto r = record_of(s); !r || content(s, w.source) != r->signed_tool && content(s, w.source) != r->previous)
                fail("the app puts in place a file the record does not name", s);
            s.files["exe"] = s.files[w.source];
            s.files.erase(w.source);
            w.pc = 4;
            return;
        case 4:
            return release(s, i);
        }
    }

    // A removal takes the installation when the Framework sets it running, before its first undo; one that cannot
    // is cancelled there. The Framework's detached deletion runs after the process has ended.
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
        case 1:  // the undo of the components' operations, never empty: step 4's operation is one
            if (!s.files.count("app")) return release(s, i);
            one_writer(s, i);
            if (fault == 1) return release(s, i);
            s.files.erase("app");
            w.pc = 2;
            return;
        case 2:  // the purge, as the owner
            if (!owns(s, i)) {
                w.pc = 3;
                return;
            }
            one_writer(s, i);
            for (auto it = s.files.begin(); it != s.files.end();) it = it->first != "exe" ? s.files.erase(it) : std::next(it);
            w.pc = 3;
            return;
        case 3:
            s.vbs_pending = true;
            return release(s, i);
        }
    }

    // The Framework's detached deletion: the tool, then the folder only if it is empty (RemoveTargetDir off).
    static void vbs(State& s) {
        s.files.erase("exe");
        if (s.files.empty()) s.folder = false;
        s.vbs_pending = false;
    }

    // The invariants in every state.
    void check_state(const State& s) {
        const std::string opens = app_opens(s);
        if (!opens.empty() && !signed_tools.count(opens)) fail("the app opens an unsigned tool " + opens, s);
        int owners = 0;
        for (const Writer& w : s.writers) owners += w.holder && s.lock == Lock::Owned ? 1 : 0;
        if (owners > 1) fail("two owners", s);
    }

    // Once every writer has ended: the app's recovery, then a check that a signed tool opens; then a clean update and
    // the app again, and a check that nothing but that update's own files is left.
    bool recoverable_before = true;
    void check_end(State s, bool installed_before, bool removed, bool whole_removal) {
        if (s.vbs_pending) vbs(s);
        if (removed) {
            if (whole_removal && s.folder && s.files.empty()) fail("removal left an empty folder", s);
            return;
        }
        if (!s.files.count("app")) return;  // nothing installed: a first installation that did not commit
        s.lock = s.lock == Lock::Abandoned ? Lock::Abandoned : Lock::Free;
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
        // A tool opened at the start, or a first installation has committed since: one opens now, and it is the
        // committed one whenever its bytes were kept.
        if (recoverable_before || !installed_before) {
            if (app_opens(s).empty()) fail("recovery kept: no signed tool opens or can be put in place", s);
            const auto r = record_of(s);
            if (r && content(s, "app") != "L" && content(s, "exe") != r->signed_tool)
                fail("recovery kept: the committed tool's bytes are gone", s);
        }
        drive(s, Kind::Update, "D9");
        drive(s, Kind::App, "");
        for (const auto& [n, c] : s.files) {
            const bool own = n == "exe" || n == "app" || n == "record" || n == "rec:D9" || n.rfind("tmp:", 0) == 0;
            if (!own) fail("orphan " + n + " after a clean update", s);
        }
        if (content(s, "exe") != "D9" || app_opens(s) != "D9") fail("a clean update did not install D9", s);
    }

    void explore(const State& initial, bool installed_before) {
        std::set<std::string> seen;
        std::vector<State> stack{initial};
        int kills = 0;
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
                for (int fault = 0; fault <= (w.faulted ? 0 : 2); ++fault) {
                    State t = s;
                    if (fault) t.writers[i].faulted = true;
                    step(t, i, fault);
                    stack.push_back(std::move(t));
                }
                if (!w.faulted && w.holder && s.owner == i && s.lock == Lock::Owned) {  // its helper is killed
                    State t = s;
                    t.writers[i].faulted = true;
                    t.writers[i].holder = false;
                    t.lock = Lock::Abandoned;
                    t.owner = -1;
                    stack.push_back(std::move(t));
                    ++kills;
                }
            }
            if (s.vbs_pending) {
                State t = s;
                vbs(t);
                stack.push_back(std::move(t));
            }
            if (!any && !s.vbs_pending) {
                bool removed = false, whole = false;
                for (const Writer& w : s.writers) {
                    removed |= w.kind == Kind::Removal && w.pc == 3 && !s.files.count("app");
                    whole |= w.kind == Kind::Removal && w.pc == 3 && !w.faulted;
                }
                check_end(s, installed_before, removed || !s.folder, whole);
            }
        }
        Q_UNUSED(kills);
        states += int(seen.size());
    }
    int states = 0;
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

// An installation whose last update's final write failed: the tool it replaced is in place, its recovery copy kept.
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

}  // namespace

class HandoffModelTests : public QObject {
    Q_OBJECT
private:
    void run(State s, std::vector<Writer> writers, bool installed_before) {
        s.writers = std::move(writers);
        Model model;
        model.recoverable_before = !app_opens(s).empty();
        model.explore(s, installed_before);
        for (const std::string& v : model.violations) qWarning("%s", v.c_str());
        QVERIFY2(model.violations.empty(), model.violations.empty() ? "" : model.violations.front().c_str());
        QVERIFY(model.states > 10);
    }
private slots:
    void twoUpdates_data() {
        QTest::addColumn<bool>("legacy");
        QTest::newRow("recorded installation") << false;
        QTest::newRow("installation from before records") << true;
    }
    void twoUpdates() {
        QFETCH(bool, legacy);
        run(legacy ? installed("L", false) : installed("D1", true),
            {writer(Kind::Update, "D2"), writer(Kind::Update, "D3")}, true);
    }
    void updateAndAppRecovery_data() { twoUpdates_data(); }
    void updateAndAppRecovery() {
        QFETCH(bool, legacy);
        run(legacy ? installed("L", false) : installed("D1", true), {writer(Kind::Update, "D2"), writer(Kind::App)},
            true);
    }
    void updateAfterAFailedFinalWrite() {
        run(not_replaced(), {writer(Kind::Update, "D2"), writer(Kind::App)}, true);
    }
    void updateAndRemoval() {
        run(installed("D1", true), {writer(Kind::Update, "D2"), writer(Kind::Removal)}, true);
    }
    void twoApps() {
        State s = installed("D1", true);
        s.files.erase("exe");
        s.files["tmp:9"] = "D1";
        run(s, {writer(Kind::App), writer(Kind::App)}, true);
    }
    void twoFirstInstallations() {
        State s;
        run(s, {writer(Kind::Fresh, "D1"), writer(Kind::Fresh, "D1")}, false);
    }
    void appWithAToolTheRecordDoesNotName() {
        // A first installation whose repair failed: the Framework's own bytes are in place, the record names the signed
        // tool. No app opens or moves them, whatever else is there.
        State s = installed("F", false);
        s.files["app"] = "D1";
        s.files["record"] = "D1|none";
        s.files["new"] = "D1";
        run(s, {writer(Kind::App), writer(Kind::App)}, true);
    }
    void removalAndApp() {
        run(installed("D1", true), {writer(Kind::Removal), writer(Kind::App)}, true);
    }
    void malformedRecordIsNoAuthority() {
        // The record's digest line is not a signed tool's, but its second token is the installed tool: an update must
        // not take that tool as the previous one.
        State s = installed("D1", false);
        s.files["record"] = "X|D1";
        Model model;
        s.writers = {writer(Kind::Update, "D2")};
        for (int guard = 0; guard < 40 && !s.writers[0].done; ++guard) model.step(s, 0, 0);
        QCOMPARE(content(s, "record"), std::string("D2|none"));
        QVERIFY(model.violations.empty());
    }
};

QTEST_GUILESS_MAIN(HandoffModelTests)
#include "handoff_model_tests.moc"
