// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>

#include <functional>
#include <map>
#include <memory>

#include "edi/online_index.hpp"
#include "online_fetch.hpp"
#include "scan_files.hpp"

class QNetworkAccessManager;

namespace edi_app {

class OnlineSourcesModel;

/// The files the app takes from the data collections (ADR-0068): every enabled source's index is read once, and
/// each entry is known under its own id, served by the first source that holds it. The `project` entries serve the
/// examples the bundled catalogue lists; a project the catalogue does not list is not an example (owner record
/// 2026-11-09: the Examples list shows exactly the tutorial cases). A download is checked against the size and digest the index records before it is used.
/// When no source holding projects could be read, `notice` says so and names the failures.
/// Which file of a collection entry, and at most how many bytes: an example's first file, or a linked experiment's
/// own file by its name, never more than its link records (edi ADR-0130).
struct CollectionWanted {
    QString member;
    std::uint64_t limit = UINT64_MAX;
    /// Whether the request is still waited for, asked at each answer; empty when it always is.
    std::function<bool()> current = {};
};

class CollectionExamples : public QObject {
    Q_OBJECT

public:
    using BytesDone = std::function<void(const QByteArray& bytes, const QString& error)>;
    using ProjectDone = std::function<void(const QUrl& archive, const QString& error)>;
    using FilesDone = std::function<void(std::shared_ptr<const ScanFiles> files, const QString& error)>;

    CollectionExamples(OnlineSourcesModel* sources, QObject* parent = nullptr);
    ~CollectionExamples() override;

    /// Read the sources again.
    void refresh();
    /// Whether a source that answered holds this entry.
    bool knows(const QString& id) const;
    /// Whether a source is still being read.
    bool loading() const { return pending_ > 0; }
    /// Why no example can be opened, or empty while a source holding projects answered or is still being read.
    QString notice() const { return notice_; }
    /// Calls `then` once the sources have been read: at once when the entry is known, after the current read when
    /// one is under way, else after a fresh read, so an outage at start-up is retried by the next request.
    void whenRead(const QString& id, std::function<void()> then);
    using Wanted = CollectionWanted;
    /// Download (or copy) the entry's file, checked against the index; `done` gets the bytes or an error.
    void fetchBytes(const QString& id, BytesDone done, FetchProgress progress = {}, Wanted wanted = {});
    /// The web addresses the entry's file `member` is read from in blocks by range, one per line in the order to try
    /// them; `done` gets them, empty when no index lists it or there is no web location, or an error when no index
    /// could be read.
    void addressOf(const QString& id, const QString& member, const std::function<void(const QString&, const QString&)>& done);
    bool heldHere(const QString& id, const QString& path) const;
    /// Download every file of an entry of several files, each checked against the index; `done` gets them in the
    /// entry's order or an error. A location that cannot be reached, or that leaves a file out, hands over to the next.
    void fetchFiles(const QString& id, const FilesDone& done);
    /// The files an entry of several files lists, from the first index that holds it, with nothing downloaded: `done`
    /// gets them (ScanFiles::bytes empty) or an error. fetchMember then reads each from that same location.
    void listFiles(const QString& id, const FilesDone& done);
    /// One file of an entry listFiles has listed, by its name, checked against `sha256`, the digest the caller's own
    /// list records: a linked scan read on demand (the owner, 2026-12-09). Read from the location that listed it, then
    /// from each other location of the entry in turn. `done` gets its bytes or an error, `offline` when no location
    /// could be reached.
    using MemberDone = std::function<void(const QByteArray& bytes, const QString& error, bool offline)>;
    void fetchMember(const QString& id, const QString& name, const QString& sha256, const MemberDone& done);
    // The files of a folder linked by its web address (a GitHub folder at its commit or a listed HTTP folder): listed
    // again from the address, then each read; prepare_scan checks them against the saved file list (ADR-0130).
    void fetchWebFiles(const QString& address, const FilesDone& done);
    /// The entry's zip in a temporary folder; `done` gets the archive or an error.
    void fetchProject(const QString& id, ProjectDone done, FetchProgress progress = {}, const std::function<bool()>& wanted = {});
    /// The file name the entry's path ends with; empty for an unknown entry.
    QString fileName(const QString& id) const;

signals:
    void noticeChanged();

private:
    struct Known {
        QStringList sources;  ///< the entry's source's locations, in order
        QString path, kind;
        long long bytes = -1;
        QString sha256;
    };
    void updateNotice();
    void addressesFrom(const QString& id, const QString& member, const QStringList& bases, int at, const QString& failed,
                       const QStringList& found, const std::function<void(const QString&, const QString&)>& done);
    // `omitted`: a location on this computer did not hold the file (left out of the app for its size), so a failure of
    // the online ones is said as the download it is.
    void fetchPaired(const QString& id, const QStringList& bases, int at, bool retried, BytesDone done, FetchProgress progress,
                     bool omitted = false, Wanted wanted = {});
    void fetchFilesAt(const QString& id, const QStringList& bases, int at, const FilesDone& done);
    void settle();
    void checkOnline(int generation, const QStringList& online, const edi::online::Index& bundled);

    QPointer<OnlineSourcesModel> sources_;
    QNetworkAccessManager* network_ = nullptr;
    QHash<QString, Known> known_;
    // What listFiles found per entry: the location that answered and each file by its name.
    struct Listed {
        QString base;
        std::map<std::string, edi::online::File> files;
    };
    QHash<QString, Listed> listed_;
    void listFilesAt(const QString& id, const QStringList& bases, int at, const FilesDone& done);
    void fetchMemberAt(const QStringList& bases, int at, const edi::online::File& file, const QString& name,
                       const QString& sha256, bool offline, const QString& failed, const MemberDone& done);
    struct Updated {
        QByteArray bytes;
        QString name;
    };
    /// Files the online collection changed since the bundled copy, downloaded in the background, by entry id.
    QHash<QString, Updated> updated_;
    QStringList failed_;
    int projects_ = 0;
    int pending_ = 0;
    QString notice_;
    // Requests for an id, answered once a source holds it or every source and online check has answered.
    QList<std::pair<QString, std::function<void()>>> waiting_;
    int checking_ = 0;  // online checks of a bundled collection still running
    std::unique_ptr<QTemporaryDir> downloads_;
    int generation_ = 0;
};

}  // namespace edi_app
