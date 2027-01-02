// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_DEMO_DRIVER_HPP
#define EDI_APP_DEMO_DRIVER_HPP

#include <QDateTime>
#include <QTextStream>
#include <QDir>
#include <QHash>
#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "edi/presentation.hpp"
#include "series_view_observer.hpp"

class QJSEngine;
class QJSValue;
class QQuickItem;
class QQuickWindow;

namespace edi_app {

class PatternChartController;
class ProjectViewModel;

// Copies the CLI project docs/user/cli/<id>/project of this build's source tree into <into>/<id>/project, for a
// test project the app does not bundle. Returns the copy's path, or an empty string when it cannot be made.
QString copy_cli_project(const QString& id, const QDir& into);

// The scripted demo mode: clicks through the app with real mouse events on controls found by
// objectName, waits for each state to settle, and saves one image per state into <dir>. The UI test
// compares those images with the committed expected set. A step whose control is missing, hidden or
// disabled stops the run with exit code 1, naming the step.
class DemoDriver : public QObject {
    Q_OBJECT

   public:
    // The whole demo is played in this many parts.
    static constexpr int kDemoParts = 3;
    // `only`: run just the steps whose image name starts with it (each opens what it needs). Else the whole demo, or
    // with `part` (1 to kDemoParts) that part of it.
    DemoDriver(QQuickWindow& window, const QString& output_dir, const QString& only = QString(), int part = 0,
               QObject* parent = nullptr);
    void start();
    /// Load a local demo script or a documentation walkthrough (ADR-0060).
    bool loadScript(const QString& path, bool documentation, QString* error);
    /// The fast replay of a documentation walkthrough (ADR-0060): every action with real input, no image, no frame
    /// comparison and no animation, and a receipt per step (replay.json) for the lesson timing model.
    void setReplay(bool on);

   private:
    // One image and the actions that lead to it, in order. An action is an objectName to click, or:
    //   key:<name>               press a key (QKeySequence spelling, e.g. key:Escape)
    //   type:<text>              type the text, a key press per character, into what has the keyboard
    //   show:<view>:<row>        scroll a list view to a row, as a user would before clicking it
    //   choose:<text>            click the open popup's entry showing <text>
    //   load-experiments:<file>  load bundled .edi files through the view-model call the file
    //                            dialog's accept makes (the dialog itself is not driven)
    //   refuse-experiments:<file>  the same load where the program must refuse it
    //   load-instrument:<file>[|<bank>]  load an instrument file into the selected experiment through the call the
    //                            Instrument file dialog's accept makes (a path under the CLI projects, or absolute)
    //   choose-instrument:<file>  choose an instrument file for the selected experiment's row, as its dialog's accept
    //                            does: a file or an experiment of several banks shows what it will fill
    //   preference:<name>=<value>   one of edi's Preferences, as its dialog sets it (a string value)
    //   theme:<light|dark|system>   the Preferences theme (the base's Colors.theme)
    //   platform:<light|dark>       the platform appearance "system" follows (AppState's seam; a
    //                               headless runner has none)
    //   pin-time:<timestamp>        the open project's created / last-modified time, so its Text is
    //                               reproducible
    //   scroll-to:<view>:<text>     scroll the text view's Flickable so the first line holding <text> is
    //                               its top line, as a user scrolls to it
    //   wait-fit                    wait until the open project's fit has ended (at most kFitWaitMs), its linked data's
    //                               download included; a scripted demo fails when the fit it asked for never started
    //   start-fit                   press the Fit button to start a fit; fails while one runs or downloads its data,
    //                               where the button is Stop
    //   capture-now                 capture this step's image a fixed time after its actions, unsettled: a
    //                               running fit's moving bar never settles
    //   resize:<width>x<height>     the window's logical size
    //   type:<text>                 type the text into the focused field
    //   expand:<group>              unfold a group, whether or not it is folded
    //   save-as:<name>              save the open project into a directory of that name in the run's
    //                               scratch directory (or at an absolute path); open-project:<name> opens one, and
    //                               a scripted demo opens a folder at an absolute path as a temporary copy
    //   timed-fit:<files>[:<stop>]  start the open scan and time it on a monotonic clock until its end is
    //                               published and nothing is calculating; then check its work (every one of
    //                               <files> datasets fitted and converged, no refusal) or fail; with <stop>,
    //                               cancel after that many files (a control that must fail)
    //   timed-reset                 time Reset fits the same way, then check the scan holds no results, the
    //                               model its pre-fit values, and Undo is available
    //   remove-scan-data            delete the data directory of the scan open-cli-project copied (a control whose start
    //                               must fail); refused for any other project
    // Each timed interval is a line of timings.tsv in the output directory. EDI_DEMO_DELAY_MS, when set, adds that
    // delay at the scan's end and inside the reset, so a control can show both intervals contain it.
    // EDI_DEMO_PERF_PROJECT, when set, is the prepared scan copy the timing steps open in place.
    struct Step {
        QString image;
        QStringList actions;
        QString description{};
        QString page{};
        QString sidebar{};
        QStringList highlights{};
        bool capture = true;
        QString fit_phase{};
        QString trace{};     // the measured step's name in the UI trace (ui_probe.hpp); empty for a set-up step
        int navigation = 0;  // +1 or -1 for a next or previous dataset press, whose selection the trace names
        bool skip_unavailable = false;  // a tab the app does not offer now (hidden or disabled) is skipped, traced
    };

    // Notes every step's part, and what is wrong with the division; keeps the steps of `part`, or all for 0.
    void divide(int part);
    void run_step();
    void check_table_room(QTextStream& line, const QString& frame, const QString& action);
    void check_report_figure(QQuickItem* figure, const QImage& drawn);
    void check_pane_borders();
    void check_assistant_panel();
    void next_action();
    bool perform(const QString& action);
    QQuickItem* find(const QString& object_name, bool must_be_usable);
    QQuickItem* locate(const QString& object_name, bool must_be_usable);
    void show_side_of(const QList<QQuickItem*>& items) const;  // the side of a small window they are on
    bool on_screen(QQuickItem* item) const;  // any part of it shown: inside the window and every clip
    // Visible and on the tab shown: no ancestor at opacity 0 (a sidebar or main-area tab not shown).
    bool drawn_on_tab(QQuickItem* item) const;
    void scroll_into_view(QQuickItem* item);
    bool click_item(QQuickItem* item, std::optional<QPointF> scene_position = std::nullopt);
    Q_SLOT void note_entry_triggered() { entry_triggered_ = true; }
    void park_pointer();
    QImage grab();  // window_.grabWindow(), bracketed in the UI trace as the driver's own work
    bool click(const QString& object_name);
    void settle_then(const std::function<void()>& next);
    // Takes out of a settled window what differs from run to run: a fading scroll bar, a folding group, the name of a
    // temporary folder, the report's date, a fit's seconds.
    void steady_then(const std::function<void()>& next, int attempts);
    // Waits until the fit has ended or, with `files`, until a running scan has fitted that many files.
    void wait_fit_then(const std::function<void()>& next, int waited_ms = 0, int files = -1);
    void wait_shown_then(const QString& object_name, const std::function<void()>& next,
                         bool require_enabled, bool wait_hidden, int waited_ms = 0);
    // A running Joint fit of a scan: until its first round has `round` points (round >= 0), or until its first Joint
    // iteration (round < 0), polled every 50 ms for at most `left` polls; the step is captured with the fit running.
    void wait_joint_then(const std::function<void()>& next, int round, int left = 1200);
    // A fit reaching iteration `iteration`; fails when it ends before it.
    void wait_iteration_then(const std::function<void()>& next, int iteration, int waited_ms = 0);
    // Presses only the status bar's Next until the running tutorial's last step; fails on a step Next cannot leave.
    void tutorial_next_then(const std::function<void()>& next, int step = -1, int waited_ms = 0, int clicked_ms = -1);
    // A fit step of a tutorial replay: the free set before the fit and the fit's outcome after it, each checked
    // against the step's expectFree and expectChi2 when the manifest gives them. False after a mismatch (failed).
    bool tutorial_fit_check(QObject* panel, int step);
    int fit_free_reported_ = -1, fit_result_reported_ = -1, sites_reported_ = -1, step_checked_ = -1, shot_step_ = -1;
    int pattern_reported_ = -1;
    // The tutorial and step whose card the replay has checked for covering what it names ("<id>/<step>").
    QString coverage_checked_;
    QString target_checked_;  // the card whose control was found on screen
    QString layout_checked_, layout_problem_, layout_settled_;
    bool fit_seen_running_ = false;
    void fail(const QString& message);
    void print_status_messages();
    bool prepareDocumentationInputs(const QJSValue& declaration, QJSValue& context, QJSEngine& engine, QString* error);
    void timed_fit_then(const std::function<void()>& next, int files, int stop_after);
    bool timed_reset();
    // Polls every few milliseconds until nothing is calculating, then calls `next`.
    void idle_then(const std::function<void()>& next, int waited_ms = 0);
    // Waits until a display catching up with a scan has drawn every pattern, then until nothing is calculating.
    void drawn_then(const std::function<void()>& next, int waited_ms = 0);
    QString scan_work(int files) const;
    void record_time(const QString& label, qint64 ms);
    // Waits until a scan view's model has read every dataset, then calls `next`.
    void wait_report_then(const std::function<void()>& next, int waited_ms = 0);
    void wait_scan_then(const std::function<void()>& next, const QString& mode, int waited_ms = 0);
    // The frame's layout faults to the sweep summary (check-layout).
    void check_layout(const QString& frame);
    void check_badges(const QString& frame);
    bool entry_triggered_ = false;  // press-entry: the entry pressed was triggered
    bool scan_read_once_ = false;  // a scan wait saw everything read once
    QHash<QString, double> sidebar_widths_;  // note-sidebar's widths, by key
    QHash<QString, QString> column_widths_;
    QElapsedTimer mark_;  // `mark`: when a timed click began
    qint64 popup_shown_ms_ = -1;  // the first frame drawing a parameter popup after the last click
    void wait_online_then(const std::function<void()>& next, int waited_ms = 0);
    // A control that appears when background work ends (the magnetic popup's groups): waits until it is shown.
    void wait_control_then(const QString& name, const std::function<void()>& next, int waited_ms = 0);
    void wait_assistant_then(const std::function<void()>& next, int waited_ms = 0, int idle_polls = 0);
    // Applies `change` and waits for the first frame swapped after a scene synchronisation that follows it, and
    // follows `ready()` turning true when given; the milliseconds from the change to that swap, or -1 when none came.
    double frame_after(const std::function<void()>& change, const std::function<bool()>& ready = {});
    // `count` changes of one kind to a scan view (zoom, pan, restyle, select, data), each timed by frame_after; the
    // samples go to frames.tsv and their median and 95th percentile to timings.tsv.
    bool timed_frames(const QString& mode, const QString& kind, int count);
    // `count` steps of the Analysis slider, each timed from the move to the frame after its calculation ended.
    bool timed_slider(int count);
    void record_samples(const QString& label, std::vector<double> samples);
    void delay_then_record();
    // Starts a load; asked whether it may replace measured data (edi ADR-0149), it agrees. False when none started.
    bool startLoad(ProjectViewModel& project, const std::function<bool()>& load);
    std::optional<bool> documentationAction(const QString& action);
    bool saveDocumentationFrame(const QString& path, QString* error);
    bool saveDocumentationManifest(const QString& status, const QString& error = {});
    QString documentationText(QString text) const;
    bool writeDocumentationJson(const QString& filename, const QJsonObject& value) const;

    QQuickWindow& window_;
    QDir output_dir_;
    std::vector<Step> steps_;
    bool availability_settled_ = false;  // the current skip_unavailable step has waited for the frame to settle once
    std::size_t current_ = 0;
    qsizetype action_ = 0;
    QImage previous_frame_;
    int settle_attempts_ = 0;
    // When the last fit was asked for, and the cores it runs on (`mark-fit-start`).
    QDateTime fit_started_;
    int fit_cores_ = 0;
    int preparing_attempts_ = 0;
    QTemporaryDir loaded_files_;
    // The UI trace's hooks (ui_probe.hpp): no-ops, with no state, where EDI_UI_INSTRUMENTATION is off.
    void trace_step_begin(const Step& step);    // a measured step starts: the trace's begin, a wait's action, the control
    void trace_issue(const QString& action);    // a measured step's action is about to be issued
    bool trace_issued(const Step& step);        // a next or previous press has been issued
    bool trace_complete(int code);              // the trace's end, when it began; true if it ends the run itself
    QString only_;
    QStringList division_;  // steps in no part or in two, and parts that begin without opening a project
    QStringList played_;    // the whole demo's steps, a line each: part, picture or played, name
#if EDI_UI_INSTRUMENTATION
    void trace_measurement(bool enter, int id, const QString& callback);
    int tool_id_ = 0;
    bool blocked_ = false;  // EDI_UI_BLOCK_MS has blocked once
    bool trace_begun_ = false;
    int complete_waits_ = 0;     // frames asked for at the end so the last steps' observations are written
    int fit_runs_at_start_ = 0;  // the fits started when the last fit button press was issued
    QString trace_scenario_;
    int request_id_ = 0;
    int navigation_request_ = 0;  // the latest issued dataset press owns the presentation
    // A measured step's action, open until the native state reaches what it asked for: then its state, the transition's
    // publication and the step itself are written, in that order and in the steps' order.
    struct Pending {
        int request = 0;
        QString name;              // the scenario's step
        QString page;              // a page the action shows
        int before = -1;           // the selection before a next or previous press
        int dataset = -1;          // the selection the press made
        QString direction;         // "next" or "previous"
        QString object;            // a main or sidebar tab button the action selects
        QPointer<QQuickItem> button;  // that button itself: a name the pages share finds another page's
        QString fit;               // "start", "running", "ended" or "settled"
        int runs = 0;              // the fits started when it was issued: one started since reaches start and running
        double issued_ms = 0.0;
    };
    std::deque<Pending> pending_;
    // A next or previous press's chart: its first swapped frame after the press, and the first frame swapped once the
    // chart has uploaded the selected dataset's own data (its settled frame).
    struct FrameWatch {
        int request = 0;
        int dataset = -1;
        qint64 base = 0;  // the chart's upload count before the press
        QPointer<QQuickItem> chart;
        QPointer<PatternChartController> controller;
        QString native;   // the selected dataset's data identity, read from the project once that dataset is applied
        qint64 generation = 0;  // the upload that presented it
        QString upload;         // that upload's points as the series objects held them after the fill
        // The measured series the chart should draw for that upload: the selected data, read from the project and
        // presented here with the chart's own view, for the upload generation it was made for.
        qint64 expected_generation = -1;
        QList<QPointF> expected;                      // finite measured points
        std::optional<edi::PatternPresentation> expected_presentation;  // what the chart should draw for it
        bool first = false, presented = false, settled = false;
        QJsonObject presentation;  // request, dataset, generation, data_identity, input
    };
    void trace_watch();
    QJsonObject trace_state();
    QQuickItem* trace_page_item(const QQuickItem* button) const;
    QString trace_item_id(QQuickItem* item);
    void trace_content(const QJsonObject& state);
    struct ContentFrame {
        QPointer<QQuickItem> root;
        QPointer<QQuickItem> page_item;
        QString page;
        QString kind;
        QString root_id;
        QString publication;
        QJsonObject accepted;
        int visit = 0;
    };
    struct ContentSelection {
        QJsonArray witnesses;
        QJsonObject sources;
        QJsonObject bindings;
        QList<ContentFrame> frames;
    };
    std::optional<ContentSelection> trace_content_selection(const Pending& pending, const QJsonObject& state);
    QJsonArray trace_render_contents(const ProjectViewModel& project, const QList<ContentFrame>& frames) const;
    QJsonObject trace_fit_frame() const;
    QJsonObject trace_series_views() const;
    void trace_wait_series_view(const QString& view, int waited_ms, const std::function<void()>& next);
    void trace_wait_tab(int request, int attempts, const std::function<void()>& next);
    QString trace_native_identity();
    void trace_frame();
    QString trace_input();
    QJsonObject trace_geometry(QQuickItem* chart) const;
    std::mutex trace_mutex_;            // the render thread reads what the GUI thread publishes for the next frame
    QJsonArray published_transitions_;  // published since the last frame was synchronised
    QJsonObject synced_displayed_;      // the last synchronised frame's native state, its transitions and number
    QJsonArray synced_transitions_;
    QJsonArray synced_frames_;          // the frame observations of the last synchronised frame
    QJsonArray synced_presented_;       // the presentations the last synchronised frame shows for the first time
    QList<ContentFrame> published_tab_contents_;
    QJsonArray synced_tab_contents_;
    QList<ContentFrame> pending_tab_contents_;
    QJsonArray synced_tab_candidates_, swapped_tab_candidates_;
    qint64 synced_frame_ = 0;
    int swapped_transition_ = 0;
    QMetaObject::Connection trace_sync_, trace_swap_;
    QList<FrameWatch> frame_watches_;   // GUI thread; the render thread reads them only while the GUI thread waits
    QString input_identity_;
    std::pair<std::uint64_t, QString> native_cache_;  // the native identity, by the project's applied view
    // The expected measured series for the chart's current upload (GUI thread), and whether what the chart draws is
    // exactly that, every drawn path whole (render thread, while the GUI thread waits).
    void trace_expect(FrameWatch& watch);
    bool trace_matches_expected(const FrameWatch& watch) const;
    QList<QPointer<QQuickItem>> page_tabs_, view_tabs_, side_tabs_;
    QPointer<QQuickItem> home_content_;
    QJsonObject rendered_content_;
    struct ContentVisit {
        QPointer<QQuickItem> root;
        int visit = 0;
        QString id;
        QString kind;
        QJsonObject accepted;
        QString publication;
    };
    QHash<QString, ContentVisit> content_visits_;  // current native content for each area, on the GUI thread
    QHash<QQuickItem*, QString> trace_items_;
    int next_trace_item_ = 0;
    int next_content_visit_ = 0;
    int next_content_publication_ = 0;
    // The main and sidebar tab buttons under `root` (a page as it is built), each found once.
    void trace_collect_tabs(QQuickItem* root);
    bool tab_inventory_sent_ = false;
    // The pages' tab bars as built, once every page is: the `tab-inventory` event.
    void trace_tab_inventory();
    QPointer<QQuickItem> series_pattern_;
    SeriesViewObserver series_view_observer_{window_};
    QPointer<PatternChartController> series_controller_;
    QJsonObject synced_fit_;
    QPointer<QQuickItem> series_evolution_, series_report_, series_figure_;
    QJsonObject synced_views_, swapped_views_;
    QJsonArray synced_series_work_;
    QHash<QString, qint64> swapped_series_work_;
    qint64 last_swapped_series_frame_ = 0;
    qint64 drawn_fit_attempt_ = 0;
    int fit_runs_ = 0;
    bool fit_running_ = false;
    bool watching_ = false;
#endif
    QElapsedTimer navigation_wait_;
    QPointer<QQuickItem> navigation_tab_;
    QQuickItem* navigation_item(const QString& object_name, bool must_be_usable);
    QElapsedTimer nav_clock_;  // the 100 ms schedule of next and previous presses
    QTimer navigation_stall_;  // ends a next or previous press that never completes
    QHash<QString, QPointer<QQuickItem>> app_bar_tabs_;  // the settle poll's tabs, found once
    // find(), reusing the item found last for the name while it is still visible, usable and on screen: for the
    // presses of a held key.
    QQuickItem* find_held(const QString& object_name, bool must_be_usable);
    QHash<QString, QPointer<QQuickItem>> held_items_;
    QElapsedTimer timer_;
    std::vector<double> pre_fit_values_;
    QString loaded_cli_project_;
    bool scripted_demo_ = false;
    struct FitAttempt;
    std::shared_ptr<FitAttempt> fit_attempt_;  // the fit the last press of the Fit button asked for
    void watch_fit_attempt();
    // Fails the step when that fit never ran; true when it did so.
    bool fit_not_started();
    // Fails a scripted step that waits for progress of a fit a press stopped before it; true when it did so.
    bool fit_stopped_short();
    bool documentation_ = false;
    bool documentation_skip_ = false;
    // A simulation's tutorial: calculated without measured data, so its Analysis and Report show no fit.
    bool documentation_simulation_ = false;
    QString documentation_script_;
    QString documentation_example_;
    QString documentation_workflow_;
    QJsonObject documentation_fixture_;
    QJsonArray documentation_dependencies_;
    QJsonArray documentation_scenes_;
    QJsonArray documentation_actions_;
    QJsonObject documentation_inputs_;

    // The fast replay (demo_replay.cpp).
    bool replay_ = false;
    QElapsedTimer replay_clock_;
    // Where a learner's pointer is: the last target it went to (the driver parks its own pointer between actions).
    QPointF replay_pointer_{-1, -1};
    QJsonArray replay_steps_;
    QJsonArray replay_events_;
    QJsonObject replay_current_;
    qint64 replay_action_started_ = -1;
    qint64 replay_step_started_ = -1;
    void replay_begin_action(const QString& action);
    void replay_end_action();
    void replay_target(QQuickItem* target);
    void replay_end_step();
    void replay_settle_then(const std::function<void()>& next, int polls, int idle);
    bool save_replay();
};

}  // namespace edi_app

#endif  // EDI_APP_DEMO_DRIVER_HPP
