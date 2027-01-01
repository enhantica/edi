// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_ENGINE_SETUP_HPP
#define EDI_APP_ENGINE_SETUP_HPP

#include <QFont>
#include <QString>
#include <memory>
#include "assistant_work_report.hpp"

class QJSEngine;
class QQmlEngine;

namespace edi_app {
class Session;

// The engine setup the host and the Qt Quick Test runner share: the values the gui-components base
// reads from its host — a writable settings file and "not a test run".
void configure_engine(QQmlEngine& engine);
void configure_engine(QQmlEngine& engine, AssistantWorkReportOptions options);
void configure_engine(QQmlEngine& engine, std::unique_ptr<Session> session);
// The organisation the settings and data folders are named after (edi ADR-0091), and the one used before it.
QString settings_organisation();
QString legacy_settings_organisation();
// ADR-0031 §3: the one app-settings store's file on the desktop, QSettings' ini file of the user scope
// (`~/.config/EasyDiffraction/EasyDiffraction.ini` on Linux and macOS).
QString settings_store_path();
// edi ADR-0091: the first start under the new organisation carries over the old one's settings store when the new
// store is empty, and moves the old data and config folders when the new ones do not exist yet, so it happens
// once. Never for a demo or test run's fresh settings. Call it after the application's names are set and before
// anything reads the settings.
void migrate_legacy_settings();
// The settings file the engine was configured with (the store, a demo or test run's fresh file, or the browser's
// copy); empty before configure_engine.
QString settings_file_path();
// In the browser, writes the settings file's current text to the page's storage at once, rather than at the next
// check (configure_engine), so a reload soon after a change finds it; nothing to do on the desktop, where the file
// is the store.
void store_settings_now();
// Use the bundled Edi Sans face before QML loads, with no hinting or runtime font merging.
void use_design_font();
// Resolve the selected face before Qt sees the script of the text it will draw.
QFont bundled_text_font(QFont font);
// A demo capture or a test run must not read or write the user's saved settings (the base's Settings:
// window geometry, preferences, theme, project location): it points them, and any default QSettings, at
// a fresh directory that lives as long as the process; it aborts when that directory cannot be created.
// Call it before configure_engine().
void use_fresh_settings();
// The folder use_fresh_settings() made, or empty when this run uses the user's own settings.
QString fresh_settings_dir();
// Qt's AppLocalDataLocation, every one of edi's own data folders lives under it. On macOS Qt asks the system for the
// home folder rather than reading HOME; this follows HOME there as on Linux, so a changed HOME (a test's own folder)
// moves edi's data with it.
QString app_local_data_location();
// Text renders with Qt's FreeType font engine (ADR-0015 §10). select_freetype_engine(), given main's
// arguments, completes QT_QPA_PLATFORM before the QGuiApplication exists: on macOS and Windows the default
// platform (cocoa, windows) gains fontengine=freetype; Linux platforms render with FreeType already.
// require_freetype_engine() then aborts unless the platform in use was started with the FreeType engine — a
// platform without it (macOS offscreen is CoreText-only) fails loudly, never falls back silently. It reads
// only public settings; the UI test's glyph comparison is the proof that FreeType renders.
void select_freetype_engine(int argc, char** argv);
void require_freetype_engine();
// Qt 6.11.2 collects QML garbage in steps, with other work in between. A program that calls this before its first QML
// engine runs each collection to its end instead, unless QV4_GC_TIMELIMIT is set. For the test programs, which destroy
// and rebuild the window in one engine: if the window goes between two steps, the class of an ObjectModel (the
// contentModel of a TabBar or SwipeView) can be freed while it is still referenced, and a later collection crashes.
// Fixed in Qt after 6.12.0. The app keeps the steps, since a whole collection stops the window for up to 0.3 s; while
// a workflow page loads, configure_engine holds collections back.
void finish_each_garbage_collection();
// Tells the engine's controller of a workflow page's Loader: garbage collections are held back while it loads.
void add_workflow_page(QObject* loader);
// The same for a tab of a page that is built after the page.
void add_later_tab(QObject* loader);
// A finished page that its Loader is about to let go of is deleted once the window has drawn its next frame, and no other
// page is built until then. For a page made without a project, so that nothing of a replaced project outlives it.
void retire_page_after_frame(QObject* page);

// How many slices the pages were built in so far.
int page_slices(const QQmlEngine* engine);
// The pages have let go of the open project, and the next one is not announced yet: pages and tabs left unfinished are
// deleted, and what is held back for them ends, unless a page that stays is still loading. Not for a handler of a
// signal that a page listens to: Qt ends the program when an object is deleted while a handler of its own runs.
void leave_unfinished_pages(QObject* engine);

}  // namespace edi_app

#endif  // EDI_APP_ENGINE_SETUP_HPP
