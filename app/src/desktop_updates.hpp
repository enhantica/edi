// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#ifndef __EMSCRIPTEN__
#include <QFileSystemWatcher>
#endif
#include <QObject>
#include <QNetworkAccessManager>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <optional>

#include "app_info.hpp"

class QNetworkReply;
class QTimer;

namespace edi_app {

/// A release's place in the order (edi ADR-0106): year, form, release counter and preview counter.
/// For example, 2026.11.31 < 26.18 < 26.18.1 < 26.19.
using ReleaseKey = std::array<quint64, 4>;
/// The key of a YY.N, YY.N.P or old YYYY.MM.N version, or none for other forms.
std::optional<ReleaseKey> release_version_key(const QString& value);
/// An update stopped between moving the installed Maintenance Tool's files aside and moving the new ones in leaves the
/// only usable copy as `<item>.old` (ADR-0109): the bundle holding `executable` on macOS, `installer-runtime` beside
/// it on Linux. When the item is not usable and the kept one is, put the kept one back and drop its mark. Returns
/// whether it did; anything else, a Windows tool, or an update holding the tool lock, changes nothing.
bool restore_kept_maintenance_tool(const QString& executable);
/// Whether this is a managed installation: an installed, numbered release with its maintenance tool, as
/// DesktopUpdates::managed decides, read without touching the tool's files.
bool desktop_installation_managed();
/// Whether the installation follows the testing channel (its shared update setting).
bool desktop_testing_channel();
/// Remove what a finished update left behind (ADR-0109). macOS and Linux, only while the item is usable and the tool
/// lock is free: `<item>.old` and its mark unless the tool named in the mark still runs, and the staging folder
/// `maintenance-update` unless the tool named in its claim still runs. Nothing on Windows, which keeps its staged tool
/// as on edi main (ADR-0109 decision 9). Returns whether it removed anything.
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
    Q_PROPERTY(bool availableTestBuild READ availableTestBuild NOTIFY availableTestBuildChanged)
    Q_PROPERTY(QList<ChangeDay> availableChanges READ availableChanges NOTIFY availableChangesChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool testBuilds READ testBuilds WRITE setTestBuilds NOTIFY testBuildsChanged)
    Q_PROPERTY(bool testBuildsWritable READ testBuildsWritable NOTIFY testBuildsWritableChanged)
    Q_PROPERTY(bool toolOpen READ toolOpen NOTIFY toolOpenChanged)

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
    /// Whether the available version is a test build, read from the testing feed (ADR-0071).
    bool availableTestBuild() const { return available_test_build_; }
    /// The latest human-readable check or launch result.
    QList<ChangeDay> availableChanges() const { return available_changes_; }
    QString status() const { return status_; }
    /// Whether the installation takes test builds (ADR-0071).
    bool testBuilds() const { return test_builds_; }
    /// Store the choice for the app and the Maintenance Tool alike, then check again on the matching feed.
    void setTestBuilds(bool on);
    /// Whether this user can change the stored choice; not in an installation made as administrator.
    bool testBuildsWritable() const { return test_builds_writable_; }
    /// Watch the shared choice beside the legacy marker at `path` and read it immediately.
    void setChannelFile(const QString& path);
    /// Whether the Maintenance Tool launched for this installation is still running.
    bool toolOpen() const { return tool_pid_ != 0; }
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
    void availableTestBuildChanged();
    void availableChangesChanged();
    void statusChanged();
    void testBuildsChanged();
    void testBuildsWritableChanged();
    void toolOpenChanged();
    void changed();
    void checkFinished(bool manual);

private:
    bool refreshChannel();
    void fetchNext();
    bool startTool(const QStringList& arguments);
    void refreshTool();
    void setToolRun(qint64 pid, const QByteArray& birth);
    QNetworkAccessManager network_;
    QNetworkReply* pending_reply_ = nullptr;
#ifndef __EMSCRIPTEN__
    QFileSystemWatcher channel_watch_;
#endif
    QString version_;
    QString maintenance_;
    QList<QUrl> feeds_;
    qsizetype next_feed_ = 0;
    bool managed_ = false;
    bool checking_ = false;
    bool manual_ = false;
    QList<ChangeDay> available_changes_;
    QString available_version_;
    bool available_test_build_ = false;
    QString status_;
    QString channel_path_;
    bool test_builds_ = false;
    bool test_builds_writable_ = false;
    QString tool_run_path_;
    qint64 tool_pid_ = 0;
    QByteArray tool_birth_;
    QTimer* tool_watch_ = nullptr;
};

/// Read validated notes through current, or all releases when current is empty; invalid input sets validity false.
QVariantList release_changes(const QByteArray& content, const QString& current, bool* valid = nullptr,
                             bool allow_preview = false);

}  // namespace edi_app
