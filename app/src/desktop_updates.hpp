// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QObject>
#include <QNetworkAccessManager>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <functional>
#include <optional>

#include "app_info.hpp"

namespace edi_app {

/// A release's place in the order (edi ADR-0106): year, form, then the numbers. Old YYYY.MM.N releases come before
/// the YY.N releases of their year, which plain numbers would not give (26.17 < 2026.11.31).
using ReleaseKey = std::array<quint64, 4>;
/// The key of a YY.N or old YYYY.MM.N version, or none for anything else.
std::optional<ReleaseKey> release_version_key(const QString& value);
/// An update stopped between moving the installed Maintenance Tool's files aside and moving the new ones in leaves the
/// only usable copy as `<item>.old` (ADR-0109): the bundle holding `executable` on macOS, `installer-runtime` beside
/// it on Linux. When the item is not usable and the kept one is, put the kept one back and drop its mark. On Windows,
/// put the signed tool in place when the Framework's final write or rename failed, only with files whose SHA-256 the
/// update's record `MaintenanceTool.expected` names, through a helper that owns the installation while it renames
/// (ADR-0109 decision 9, steps 5c and 5d). Returns whether it did; anything else, or a run holding the installation,
/// changes nothing.
bool restore_kept_maintenance_tool(const QString& executable);
/// The app run with --restore-maintenance-tool, elevated on Windows when the user opens Update or Maintenance in a
/// protected folder: restore_kept_maintenance_tool for the installed tool and nothing else. 0 once the tool is there.
int restore_maintenance_tool_command();
/// Windows: the update recorded a new signed tool, but the tool in place is still the one it replaced and nothing can
/// put the new one there: the final write failed and no checked copy is left (ADR-0109 decision 9, step 5c).
bool windows_tool_not_updated(const QString& executable);
/// Windows: whether the app may open `executable`: with the update's record, only the signed tool or the one it
/// replaced; without one, any (ADR-0109 decision 9).
bool windows_tool_recorded(const QString& executable);
/// Remove what a finished update left behind (ADR-0109). macOS and Linux, only while the item is usable and the tool
/// lock is free: `<item>.old` and its mark unless the tool named in the mark still runs, and the staging folder
/// `maintenance-update` unless the tool named in its claim still runs. Nothing on Windows, where the update itself
/// leaves no staging. Returns whether it removed anything.
bool remove_maintenance_tool_leftovers(const QString& executable);

/// Managed desktop release availability and maintenance-tool launch (ADR-0072, versions ADR-0106).
class DesktopUpdates : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool managed READ managed CONSTANT)
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged)
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(QString availableVersion READ availableVersion NOTIFY availableVersionChanged)
    Q_PROPERTY(QList<ChangeDay> availableChanges READ availableChanges NOTIFY availableChangesChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool launching READ launching NOTIFY launchingChanged)

public:
    /// Use the installed maintenance tool and bundled distribution policy.
    explicit DesktopUpdates(QObject* parent = nullptr);
    /// Construct against an explicit installed identity and transport; the caller owns the parent.
    DesktopUpdates(QString version, QString maintenance, QList<QUrl> feeds, bool automatic,
                   QObject* parent = nullptr);
    /// Whether this is an installed, numbered native release with an executable maintenance tool.
    bool managed() const { return managed_; }
    /// Whether a bounded metadata request is in progress.
    bool checking() const { return checking_; }
    /// Whether the recorded available release is newer than the running release.
    bool available() const { return !available_version_.isEmpty(); }
    /// The validated available release version, or an empty string.
    QString availableVersion() const { return available_version_; }
    /// The latest human-readable check or launch result.
    QList<ChangeDay> availableChanges() const { return available_changes_; }
    QString status() const;
    bool launching() const { return launching_; }
    /// Check metadata independently of optional notification preferences; ignore overlapping requests.
    Q_INVOKABLE void checkNow(bool manual = false);
    /// Launch the fixed installed updater; call only after the existing unsaved-work guard succeeds.
    Q_INVOKABLE bool startUpdate();
    Q_INVOKABLE bool startMaintenance();
    /// Compare validated release versions by their key; invalid identities are never newer.
    Q_INVOKABLE bool newerVersion(const QString& candidate, const QString& previous) const;
    /// Bundled release notes through the running release, newest first; malformed history yields none.
    Q_INVOKABLE QList<ChangeDay> releaseChanges() const;

signals:
    // One change signal per property (app-lint); `changed` follows any of them.
    void checkingChanged();
    void availableChanged();
    void availableVersionChanged();
    void availableChangesChanged();
    void statusChanged();
    void launchingChanged();
    /// After a start that returned false with `launching` set: whether the tool opened.
    void launchFinished(bool launched);
    void changed();
    void checkFinished(bool manual);

private:
    bool launchTool(const QStringList& arguments, bool allowed, const QString& failure);
    void restoreInBackground(std::function<void()> then);
    void refreshToolNote();
    void continueLaunch(const QStringList& arguments, const QString& failure);
    QString tool_not_updated_note() const;
    QString tool_not_recorded_message() const;
#if defined(Q_OS_WIN)
    void restoreElevated(const QStringList& arguments, const QString& failure);
#endif
    void fetchNext();
    QNetworkAccessManager network_;
    QString version_;
    QString maintenance_;
    QList<QUrl> feeds_;
    qsizetype next_feed_ = 0;
    bool managed_ = false;
    bool launching_ = false;
    bool checking_ = false;
    bool manual_ = false;
    QList<ChangeDay> available_changes_;
    QString available_version_;
    QString status_;
    // Windows: a Maintenance Tool an update could not replace, said whatever later checks report.
    QString tool_note_;
};

/// Read validated notes through current, or all releases when current is empty; invalid input sets validity false.
QVariantList release_changes(const QByteArray& content, const QString& current, bool* valid = nullptr,
                             bool allow_preview = false);

}  // namespace edi_app
