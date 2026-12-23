// SPDX-License-Identifier: BSD-3-Clause
#include "collection_examples.hpp"

#include <algorithm>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QScopeGuard>
#include <QUrl>

#include <stdexcept>
#include <utility>

#include "edi/online_fetch.hpp"
#include "edi/online_index.hpp"
#include "edi/online_link.hpp"
#include "edi/online_location.hpp"
#include "online_fetch.hpp"
#include "online_sources.hpp"

namespace edi_app {
namespace {
Q_LOGGING_CATEGORY(lcCollection, "edi.collection")

QString bundled_project(const QString& id) {
    if (id.contains(u'/') || id.contains(u'\\')) return {};
    return QStringLiteral(":/edi/examples/projects/") + id + QStringLiteral(".zip");
}

// COD is read through its search service and publishes no collection index (edi ADR-0068); only a COD source pointed
// at a folder is read as a collection. Asking COD for an index fails everywhere, and in the browser the request is
// refused outright.
bool cod_service(const OnlineSourcesModel& sources, const QString& id) {
    const QUrl url(sources.urlOf(id));
    return sources.isCod(id) && !url.isLocalFile() && url.scheme() != QStringLiteral("file");
}

// A location on this computer: the copy of the collection installed with the app.
bool local_location(const QString& base) {
    const QUrl url(base);
    return url.isLocalFile() || url.scheme().isEmpty() || url.scheme() == QStringLiteral("file");
}
}  // namespace

CollectionExamples::CollectionExamples(OnlineSourcesModel* sources, QObject* parent) : QObject(parent), sources_(sources) {
    if (sources_) connect(sources_, &OnlineSourcesModel::sourcesChanged, this, &CollectionExamples::refresh);
    refresh();
}

CollectionExamples::~CollectionExamples() = default;

void CollectionExamples::refresh() {
    const int generation = ++generation_;
    known_.clear();
    updated_.clear();
    failed_.clear();
    projects_ = 0;
    checking_ = 0;
    // Every enabled source, once, whatever kinds it holds: the tutorials take a structure and a pattern, the
    // Examples list the projects.
    QList<OnlineSourcesModel::Source> sources;
    if (sources_)
        for (const char* kind : {"project", "structure", "experiment", "data"})
            for (const OnlineSourcesModel::Source& source : sources_->sourcesFor(QString::fromLatin1(kind)))
                if (std::none_of(sources.cbegin(), sources.cend(), [&source](const OnlineSourcesModel::Source& s) { return s.id == source.id; }) &&
                    !cod_service(*sources_, source.id))
                    sources.append(source);
    pending_ = static_cast<int>(sources.size());
    updateNotice();
    if (pending_ == 0) settle();
    for (const OnlineSourcesModel::Source& source : sources) {
        // A source with a copy on this computer (the app's bundled collection) is read from it at once; its online
        // locations are only asked in the background for what is new or changed, so no open waits for the network
        // (the owner, 2026-11-17).
        const QStringList all = sources_->urlsOf(source.id);
        QStringList local, online;
        for (const QString& base : all) (local_location(base) ? local : online).append(base);
        const bool bundled = !local.isEmpty() && !online.isEmpty();
        const QStringList bases = bundled ? local + online : all;
        const QStringList read = bundled ? local : all;
        const QString sourceName = source.name;
        fetch_from(this, network_, read, QStringLiteral("index.json"), edi::online::kMetadataBytes,
                  [this, generation, bases, online, bundled, sourceName](const QByteArray& bytes, const QString& error, bool) {
                      if (generation != generation_) return;
                      --pending_;
                      edi::online::Index index;
                      try {
                          if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
                          index = edi::online::parse_index(bytes.toStdString());
                      } catch (const std::exception& problem) {
                          qCInfo(lcCollection, "collection %s not read: %s", qPrintable(sourceName), problem.what());
                          failed_.append(sourceName + QStringLiteral(": ") + QString::fromUtf8(problem.what()));
                          updateNotice();
                          if (pending_ == 0) settle();
                          return;
                      }
                      for (const edi::online::Entry& entry : index.entries) {
                          if (entry.files.empty()) continue;
                          const QString id = QString::fromStdString(entry.id);
                          if (known_.contains(id)) continue;  // the first source holding an id serves it
                          const edi::online::File& file = entry.files.front();
                          known_.insert(id, {bases, QString::fromStdString(file.path), QString::fromStdString(entry.kind), file.bytes,
                                             QString::fromStdString(file.sha256)});
                          if (entry.kind != "project") continue;
                          ++projects_;
                      }
                      updateNotice();
                      // Started first, so a request for an id only the online collection holds waits for it.
                      if (bundled) checkOnline(generation, online, index);
                      if (pending_ == 0) settle();
                  });
    }
}

// The online collection's index against the bundled one: an entry it adds is served from online, and a file it
// changed is downloaded now and used from then on; until it has arrived the bundled file serves. Offline nothing
// changes.
// Whether the copy on this computer that serves `id` holds its file at `path`.
bool CollectionExamples::heldHere(const QString& id, const QString& path) const {
    const auto it = known_.constFind(id);
    if (it == known_.constEnd()) return false;
    for (const QString& base : it->sources) {
        const QUrl url(base);
        if (url.isLocalFile() || url.scheme().isEmpty()) {
            const QString root = url.isLocalFile() ? url.toLocalFile() : base;
            return QFileInfo(QDir(root).filePath(path)).isFile();
        }
    }
    return false;
}

void CollectionExamples::checkOnline(int generation, const QStringList& online, const edi::online::Index& bundled) {
    ++checking_;
    fetch_from(this, network_, online, QStringLiteral("index.json"), edi::online::kMetadataBytes,
               [this, generation, online, bundled = bundled](const QByteArray& bytes, const QString& error, bool) {
        // A network callback must not throw: a failure here only leaves the copy as it was.
        try {
        if (generation != generation_) return;
        --checking_;
        // Whatever the answer, the requests waiting for it are answered after it.
        const auto answered = qScopeGuard([this] {
            if (pending_ == 0) settle();
        });
        edi::online::Index index;
        try {
            if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
            index = edi::online::parse_index(bytes.toStdString());
        } catch (const std::exception& problem) {
            qCInfo(lcCollection, "online collection not checked: %s", problem.what());
            return;
        }
        for (const edi::online::Entry& entry : index.entries) {
            if (entry.files.empty()) continue;
            const QString id = QString::fromStdString(entry.id);
            const edi::online::File& file = entry.files.front();
            const edi::online::Entry* old = edi::online::find(bundled, entry.id);
            if (old == nullptr) {
                if (known_.contains(id)) continue;  // an earlier source holds it
                known_.insert(id, {online, QString::fromStdString(file.path), QString::fromStdString(entry.kind), file.bytes,
                                   QString::fromStdString(file.sha256)});
                if (entry.kind == "project") ++projects_;
                continue;
            }
            if (old->files.empty() || (old->files.front().sha256 == file.sha256 && old->files.front().bytes == file.bytes)) continue;
            // An item the app's copy leaves out for its size waits for its first Open, changed or not (ADR-0068): only
            // a file the copy holds is brought up to date in the background.
            if (!heldHere(id, QString::fromStdString(old->files.front().path))) continue;
            const QString name = QString::fromStdString(edi::online::file_name(file));
            fetch_from(this, network_, online, QString::fromStdString(file.path), edi::online::body_bound(file.bytes),
                       [this, generation, id, file = file, name](const QByteArray& fetched, const QString& fetchError, bool) {
                try {
                    if (generation != generation_ || !fetchError.isEmpty()) return;
                    if (!content_problem(fetched, file.bytes, QString::fromStdString(file.sha256), name).isEmpty()) return;
                    updated_.insert(id, {fetched, name});
                } catch (...) {
                    qCInfo(lcCollection, "online collection update not kept");
                }
            });
        }
        updateNotice();
        } catch (...) {
            qCInfo(lcCollection, "online collection not checked");
        }
    });
}

void CollectionExamples::updateNotice() {
    QString notice;
    if (pending_ == 0 && projects_ == 0)
        notice = failed_.isEmpty()
                     ? tr("No online source holds example projects; enable or add one in Preferences")
                     : tr("The example projects can't be downloaded. %1").arg(failed_.join(QStringLiteral("; ")));
    if (notice == notice_) return;
    notice_ = notice;
    emit noticeChanged();
}

// Every request that waited for the sources to be read gets its answer, in order: at once for an id a source holds,
// and for any other once the online checks have answered too, so an entry published since the bundled copy is not
// reported absent while its index is still being read. A request made while they run joins the next round.
void CollectionExamples::settle() {
    QList<std::function<void()>> ready;
    QList<std::pair<QString, std::function<void()>>> still;
    for (auto& [id, then] : std::exchange(waiting_, {}))
        (knows(id) || checking_ == 0 ? ready.append(std::move(then)) : still.append({id, std::move(then)}));
    waiting_ = std::move(still);
    for (const std::function<void()>& then : ready) then();
}

bool CollectionExamples::knows(const QString& id) const {
    return known_.contains(id) || QFile::exists(bundled_project(id));
}

void CollectionExamples::whenRead(const QString& id, std::function<void()> then) {
    if (knows(id)) {
        then();
        return;
    }
    waiting_.append({id, std::move(then)});
    // A read or a check still running answers it; reading again now would drop their answers.
    if (pending_ == 0 && checking_ == 0) refresh();
}

QString CollectionExamples::fileName(const QString& id) const {
    if (QFile::exists(bundled_project(id))) return id + QStringLiteral(".zip");
    if (const auto updated = updated_.constFind(id); updated != updated_.constEnd()) return updated->name;
    const auto it = known_.constFind(id);
    if (it == known_.constEnd()) return {};
    edi::online::File file;
    file.path = it->path.toStdString();
    return QString::fromStdString(edi::online::file_name(file));
}

void CollectionExamples::fetchBytes(const QString& id, BytesDone done, FetchProgress progress, Wanted wanted) {
    // A named file (linked data) is always read from the entry's sources: the bundled project and a background update
    // are an example's first file.
    QFile bundled(wanted.member.isEmpty() ? bundled_project(id) : QString());
    if (wanted.member.isEmpty() && bundled.exists()) {
        if (!bundled.open(QIODevice::ReadOnly)) {
            done({}, tr("The bundled example could not be read"));
            return;
        }
        // Never more than the caller takes, however the file changed since it was installed.
        const qint64 size = bundled.size();
        const QByteArray bytes =
            bundled.read((wanted.limit >= static_cast<quint64>(size) ? size : static_cast<qint64>(wanted.limit)) + 1);
        if (static_cast<quint64>(bytes.size()) > wanted.limit) {
            done({}, tr("The bundled example is larger than expected"));
            return;
        }
        if (progress) progress(bytes.size(), bytes.size());
        done(bytes, {});
        return;
    }
    const auto it = known_.constFind(id);
    if (it == known_.constEnd()) {
        done({}, tr("No online source that answered holds '%1'").arg(id));
        return;
    }
    // A newer version the background check already downloaded.
    if (const auto updated = updated_.constFind(id); wanted.member.isEmpty() && updated != updated_.constEnd() &&
                                                     static_cast<quint64>(updated->bytes.size()) <= wanted.limit) {
        if (progress) progress(updated->bytes.size(), updated->bytes.size());
        done(updated->bytes, {});
        return;
    }
    if (progress) progress(0, it->bytes);
    fetchPaired(id, it->sources, 0, false, std::move(done), std::move(progress), false, std::move(wanted));
}

void CollectionExamples::addressOf(const QString& id, const QString& member,
                                   const std::function<void(const QString&, const QString&)>& done) {
    const auto it = known_.constFind(id);
    if (it == known_.constEnd()) {
        done({}, tr("No online source that answered holds '%1'").arg(id));
        return;
    }
    // The web locations; a folder location has no ranges.
    QStringList bases;
    for (const QString& each : it->sources)
        if (each.startsWith(QLatin1String("https://")) || each.startsWith(QLatin1String("http://"))) bases.append(each);
    addressesFrom(id, member, bases, 0, {}, {}, done);
}

// Every web location's own index, in turn: each that lists the file gives its own address for it (its own path at its
// own origin), so a location is never asked for a path another index gives. The answer is those addresses, one per
// line, in the order of the locations; empty when none lists it, an error only when no index could be read at all.
void CollectionExamples::addressesFrom(const QString& id, const QString& member, const QStringList& bases, int at,
                                       const QString& failed, const QStringList& found,
                                       const std::function<void(const QString&, const QString&)>& done) {
    if (at >= bases.size()) {
        if (!found.isEmpty()) done(found.join(QLatin1Char('\n')), {});
        else done({}, failed);
        return;
    }
    const QString& base = bases.at(at);
    const QUrl index(QString::fromStdString(edi::online::location_url(base.toStdString(), "index.json")));
    const QPointer<CollectionExamples> receiver(this);
    fetch_url(this, network_, index, edi::online::kMetadataBytes,
              [receiver, id, member, bases, at, failed, found, done](const QByteArray& bytes, const QString& error, bool) {
        if (!receiver) return;
        QStringList more = found;
        // A location whose index could not be read keeps the first such error, unless an index answered.
        QString why = failed;
        if (!error.isEmpty()) {
            if (why.isNull()) why = error;
        } else {
            why = QString("");
            try {
                const edi::online::Index parsed = edi::online::parse_index(bytes.toStdString());
                const edi::online::Entry* entry = edi::online::find(parsed, id.toStdString());
                const std::string own = member.toStdString();
                if (entry != nullptr)
                    for (const edi::online::File& each : entry->files)
                        // The named file only; the only file stands in just for a link saved without a name.
                        if ((own.empty() && entry->files.size() == 1) || (!own.empty() && (each.path == own || each.path.ends_with("/" + own)))) {
                            more.append(QString::fromStdString(
                                edi::online::location_url(bases.at(at).toStdString(), each.path)));
                            break;
                        }
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): a broken index lists nothing
            }
        }
        receiver->addressesFrom(id, member, bases, at + 1, why, more, done);
    });
}


namespace {
QUrl located(const QString& root, const QString& path) {
    QUrl out(QString::fromStdString(edi::online::location_url(root.toStdString(), path.toStdString())));
    return out.scheme().isEmpty() ? QUrl::fromLocalFile(out.toString()) : out;
}
}  // namespace

void CollectionExamples::fetchFiles(const QString& id, const FilesDone& done) {
    const auto it = known_.constFind(id);
    if (it == known_.constEnd()) {
        done({}, tr("No online source that answered holds '%1'").arg(id));
        return;
    }
    fetchFilesAt(id, it->sources, 0, done);
}

void CollectionExamples::listFiles(const QString& id, const FilesDone& done) {
    const auto it = known_.constFind(id);
    if (it == known_.constEnd()) {
        done({}, tr("No online source that answered holds '%1'").arg(id));
        return;
    }
    listFilesAt(id, it->sources, 0, done);
}

void CollectionExamples::listFilesAt(const QString& id, const QStringList& bases, int at, const FilesDone& done) {
    if (at >= bases.size()) {
        done({}, tr("No online source that answered holds '%1'").arg(id));
        return;
    }
    const QString& base = bases.at(at);
    const QPointer<CollectionExamples> receiver(this);
    fetch_url(this, network_, located(base, QStringLiteral("index.json")), edi::online::kMetadataBytes,
              [receiver, id, bases, at, base, done](const QByteArray& bytes, const QString& error, bool unreachable) {
        if (!receiver) return;
        if (!error.isEmpty()) {
            if (unreachable) receiver->listFilesAt(id, bases, at + 1, done);
            else done({}, error);
            return;
        }
        auto files = std::make_shared<ScanFiles>();
        Listed listed{base, {}};
        try {
            const edi::online::Index index = edi::online::parse_index(bytes.toStdString());
            const edi::online::Entry* entry = edi::online::find(index, id.toStdString());
            if (entry == nullptr) {
                receiver->listFilesAt(id, bases, at + 1, done);
                return;
            }
            files->members = edi::online::entry_members(*entry);
            for (const edi::online::File& file : entry->files) listed.files.emplace(edi::online::file_name(file), file);
        } catch (const std::exception& problem) {
            done({}, QString::fromUtf8(problem.what()));
            return;
        }
        receiver->listed_.insert(id, std::move(listed));
        done(files, {});
    });
}

void CollectionExamples::fetchMember(const QString& id, const QString& name, const QString& sha256,
                                     const MemberDone& done) {
    const auto it = listed_.constFind(id);
    const auto file = it == listed_.constEnd() ? decltype(it->files)::const_iterator{} : it->files.find(name.toStdString());
    if (it == listed_.constEnd() || file == it->files.end()) {
        done({}, tr("'%1' does not list its file '%2'").arg(id, name), false);
        return;
    }
    // The location that listed it first, then the entry's other locations: they hold the same files at the same paths.
    QStringList bases{it->base};
    if (const auto known = known_.constFind(id); known != known_.constEnd())
        for (const QString& base : known->sources)
            if (!bases.contains(base) && !QUrl(base).isLocalFile()) bases.append(base);
    fetchMemberAt(bases, 0, file->second, name, sha256, true, {}, done);
}

void CollectionExamples::fetchMemberAt(const QStringList& bases, int at, const edi::online::File& file, const QString& name,
                                       const QString& sha256, bool offline, const QString& failed, const MemberDone& done) {
    if (at >= bases.size()) {
        done({}, failed.isEmpty() ? tr("No online source serves '%1'").arg(name) : failed, offline);
        return;
    }
    const QPointer<CollectionExamples> receiver(this);
    fetch_url(this, network_, located(bases.at(at), QString::fromStdString(file.path)), edi::online::body_bound(file.bytes),
              [receiver, bases, at, file, name, sha256, offline, done](const QByteArray& data, const QString& failure,
                                                                     bool unreachable) {
        if (!receiver) return done({}, tr("The data collections are not available"), false);
        QString problem = failure;
        if (problem.isEmpty()) problem = content_problem(data, file.bytes, sha256, name);
        if (problem.isEmpty()) return done(data, {}, false);
        // Offline only when no location could be reached at all.
        receiver->fetchMemberAt(bases, at + 1, file, name, sha256, offline && unreachable && !failure.isEmpty(), problem,
                                done);
    });
}

// The index and the files come from one location, read in this operation, as for one file (fetchPaired).
void CollectionExamples::fetchFilesAt(const QString& id, const QStringList& bases, int at, const FilesDone& done) {
    if (at >= bases.size()) {
        done({}, tr("No online source that answered holds '%1'").arg(id));
        return;
    }
    const QString& base = bases.at(at);
    const QPointer<CollectionExamples> receiver(this);
    fetch_url(this, network_, located(base, QStringLiteral("index.json")), edi::online::kMetadataBytes,
              [receiver, id, bases, at, base, done](const QByteArray& bytes, const QString& error, bool unreachable) {
        if (!receiver) return;
        if (!error.isEmpty()) {
            if (unreachable) receiver->fetchFilesAt(id, bases, at + 1, done);
            else done({}, error);
            return;
        }
        auto files = std::make_shared<ScanFiles>();
        std::vector<edi::online::File> listed;
        try {
            const edi::online::Index index = edi::online::parse_index(bytes.toStdString());
            const edi::online::Entry* entry = edi::online::find(index, id.toStdString());
            if (entry == nullptr) {
                receiver->fetchFilesAt(id, bases, at + 1, done);
                return;
            }
            files->members = edi::online::entry_members(*entry);
            listed = entry->files;
        } catch (const std::exception& problem) {
            done({}, QString::fromUtf8(problem.what()));
            return;
        }
        // One file at a time, in the entry's order.
        // The chain holds itself weakly: only a request under way keeps it, and a running step keeps it to its end.
        auto next = std::make_shared<std::function<void(std::size_t)>>();
        const std::weak_ptr<std::function<void(std::size_t)>> itself = next;
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
        *next = [receiver, id, bases, at, base, done, files, listed, itself](std::size_t i) {
            const std::shared_ptr<std::function<void(std::size_t)>> running = itself.lock();
            if (!receiver || !running) return;
            if (i == listed.size()) return done(files, {});
            const edi::online::File& file = listed[i];
            fetch_url(receiver, receiver->network_, located(base, QString::fromStdString(file.path)), edi::online::body_bound(file.bytes),
                      [receiver, id, bases, at, done, files, file, i, running](const QByteArray& data, const QString& failure, bool offline) {
                if (!receiver) return;
                if (!failure.isEmpty()) {
                    // A copy that leaves the file out (the app's own, for its size): the next location.
                    if (offline && at + 1 < bases.size()) receiver->fetchFilesAt(id, bases, at + 1, done);
                    else done({}, failure);
                    return;
                }
                const QString name = QString::fromStdString(edi::online::file_name(file));
                if (const QString problem = content_problem(data, file.bytes, QString::fromStdString(file.sha256), name);
                    !problem.isEmpty()) {
                    done({}, problem);
                    return;
                }
                const auto slash = file.path.rfind('/');
                files->bytes[slash == std::string::npos ? file.path : file.path.substr(slash + 1)] = data.toStdString();
                (*running)(i + 1);
            });
        };
        (*next)(0);
    });
}

void CollectionExamples::fetchWebFiles(const QString& address, const FilesDone& done) {
    const QPointer<CollectionExamples> receiver(this);
    auto resolve = std::make_shared<edi::online::Resolve>(address.toStdString());
    auto files = std::make_shared<ScanFiles>();
    auto located = std::make_shared<std::vector<edi::online::LocatedFile>>();
    // Both chains hold themselves weakly: only a request under way keeps them, and a running step keeps its own to its end.
    auto next = std::make_shared<std::function<void(std::size_t)>>();
    const std::weak_ptr<std::function<void(std::size_t)>> next_itself = next;
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
    *next = [receiver, done, files, located, next_itself](std::size_t i) {
        const std::shared_ptr<std::function<void(std::size_t)>> running = next_itself.lock();
        if (!receiver || !running) return;
        if (i == located->size()) return done(files, {});
        const edi::online::LocatedFile file = (*located)[i];
        fetch_url(receiver, receiver->network_, QUrl(QString::fromStdString(file.url)), edi::online::body_bound(file.bytes),
                  [receiver, done, files, file, i, running](const QByteArray& data, const QString& failure, bool) {
                      if (!receiver) return;
                      if (!failure.isEmpty()) return done({}, failure);
                      // An HTTP listing gives no SHA-256: the file's own, checked by the saved list's digest.
                      if (files->members[i].sha256.empty()) {
                          files->members[i].sha256 = edi::online::sha256_hex(data.toStdString());
                          files->members[i].bytes = static_cast<long long>(data.size());
                      }
                      files->bytes[file.name] = data.toStdString();
                      (*running)(i + 1);
                  });
    };
    auto step = std::make_shared<std::function<void()>>();
    const std::weak_ptr<std::function<void()>> itself = step;
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
    *step = [receiver, resolve, files, located, next, itself, done, address] {
        const std::shared_ptr<std::function<void()>> running = itself.lock();
        if (!receiver || !running) return;
        if (resolve->done()) {
            if (!resolve->ok()) return done({}, QString::fromStdString(resolve->error()));
            if (!resolve->location().folder) return done({}, tr("%1 is no longer a folder").arg(address));
            for (const edi::online::LocatedFile& file : resolve->location().files) {
                files->members.push_back({file.name, file.sha256, file.bytes});
                located->push_back(file);
            }
            (*next)(0);
            return;
        }
        fetch_url(receiver, receiver->network_, QUrl(QString::fromStdString(resolve->url())), edi::online::kMetadataBytes,
                  [receiver, resolve, running](const QByteArray& bytes, const QString& error, bool unreachable) {
                      if (!receiver) return;
                      if (error.isEmpty())
                          resolve->answered(bytes.toStdString());
                      else
                          resolve->failed(error.toStdString(), unreachable);
                      (*running)();
                  });
    };
    (*step)();
}

// The file and the index it is checked against come from the same location, the index read in this operation: the
// first location that answers serves both, the next only after an outage, so a file from the online collection is
// never checked against the bundled copy's index or against an index read before the collection moved on. A file that
// still disagrees with that index (a publication between the two reads) is read once more, index first.
void CollectionExamples::fetchPaired(const QString& id, const QStringList& bases, int at, bool retried, BytesDone done,
                                     FetchProgress progress, bool omitted, Wanted wanted) {
    if (at >= bases.size()) {
        done({}, tr("No online source that answered holds '%1'").arg(id));
        return;
    }
    const QString& base = bases.at(at);
    const bool here = QUrl(base).isLocalFile() || QUrl(base).scheme().isEmpty();
    // A file the app does not hold could not be downloaded: said as what it is, with what the location answered.
    const auto failed = [id, omitted](const QString& error) {
        return omitted ? tr("'%1' is not installed with the app: it is downloaded from the online collection the first "
                            "time it is opened, and the download did not succeed (%2). Check the internet connection "
                            "and open it again.").arg(id, error)
                       : error;
    };
    const auto url = [](const QString& root, const QString& path) {
        QUrl out(QString::fromStdString(edi::online::location_url(root.toStdString(), path.toStdString())));
        return out.scheme().isEmpty() ? QUrl::fromLocalFile(out.toString()) : out;
    };
    const QPointer<CollectionExamples> receiver(this);
    fetch_url(this, network_, url(base, QStringLiteral("index.json")), edi::online::kMetadataBytes,
              // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
              [receiver, id, bases, at, retried, done = std::move(done), progress = std::move(progress), base, url, omitted, here, failed, wanted = std::move(wanted)](const QByteArray& bytes, const QString& error, bool unreachable) {
        if (!receiver) return;
        if (wanted.current && !wanted.current()) return done({}, {});  // ended: no retry, and nothing of it is kept
        if (!error.isEmpty()) {
            if (unreachable && at + 1 < bases.size()) receiver->fetchPaired(id, bases, at + 1, retried, done, progress, omitted, wanted);
            else done({}, failed(error));
            return;
        }
        edi::online::File file;
        try {
            const edi::online::Index index = edi::online::parse_index(bytes.toStdString());
            const edi::online::Entry* entry = edi::online::find(index, id.toStdString());
            // An index that answers without the entry or its file: the next location's, which may list it.
            if (entry == nullptr || entry->files.empty()) {
                if (at + 1 < bases.size()) receiver->fetchPaired(id, bases, at + 1, retried, done, progress, omitted, wanted);
                else done({}, tr("No online source that answered holds '%1'").arg(id));
                return;
            }
            // An experiment's own file by its name; an example's first file.
            const std::string own = wanted.member.toStdString();
            // A named file is never stood in for by another, even an entry's only one.
            const auto listed = own.empty()
                                    ? entry->files.begin()
                                    : std::find_if(entry->files.begin(), entry->files.end(), [&](const edi::online::File& f) {
                                          return f.path == own || f.path.ends_with("/" + own);
                                      });
            if (listed == entry->files.end()) {
                if (at + 1 < bases.size()) receiver->fetchPaired(id, bases, at + 1, retried, done, progress, omitted, wanted);
                else done({}, tr("'%1' does not list its file '%2'").arg(id, wanted.member));
                return;
            }
            file = *listed;
        } catch (const std::exception& problem) {
            done({}, QString::fromUtf8(problem.what()));
            return;
        }
        const QString path = QString::fromStdString(file.path);
        const QString name = QString::fromStdString(edi::online::file_name(file));
        const auto it = receiver->known_.find(id);
        if (it != receiver->known_.end()) {
            it->path = path;
            it->bytes = file.bytes;
            it->sha256 = QString::fromStdString(file.sha256);
        }
        fetch_url(receiver, receiver->network_, url(base, path), std::min(wanted.limit, edi::online::body_bound(file.bytes)),
                  [receiver, id, bases, at, retried, done, progress, file, name, omitted, here, failed, wanted](const QByteArray& data, const QString& failure, bool offline) {
            if (!receiver) return;
            if (wanted.current && !wanted.current()) return done({}, {});
            if (!failure.isEmpty()) {
                // The app's own copy leaves out a large file: the next location is the online collection.
                if (offline && at + 1 < bases.size()) receiver->fetchPaired(id, bases, at + 1, retried, done, progress, omitted || here, wanted);
                else done({}, failed(failure));
                return;
            }
            const QString problem = content_problem(data, file.bytes, QString::fromStdString(file.sha256), name);
            if (problem.isEmpty()) done(data, {});
            else if (!retried) receiver->fetchPaired(id, bases, at, true, done, progress, omitted, wanted);
            else done({}, failed(problem));
        }, [progress, expected = file.bytes](qint64 received, qint64 total) {
            if (progress) progress(received, total > 0 ? total : expected);
        });
    });
}

void CollectionExamples::fetchProject(const QString& id, ProjectDone done, FetchProgress progress, const std::function<bool()>& wanted) {
    const QString name = fileName(id);
    fetchBytes(id, [this, name, done = std::move(done), wanted](const QByteArray& bytes, const QString& error) {
        if (wanted && !wanted()) {
            done({}, {});  // nothing is written for a request whose project has gone
            return;
        }
        if (!error.isEmpty()) {
            done({}, error);
            return;
        }
        if (!downloads_) downloads_ = std::make_unique<QTemporaryDir>();
        if (!downloads_->isValid()) {
            done({}, tr("No temporary folder for the download"));
            return;
        }
        QDir folder(downloads_->path());
        QString sub = QString::number(QDateTime::currentMSecsSinceEpoch(), 36);
        int n = 0;
        while (folder.exists(sub)) sub += QString::number(++n);
        folder.mkdir(sub);
        const QString path = folder.filePath(sub + u'/' + name);
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size()) {
            done({}, tr("The download could not be written to %1").arg(path));
            return;
        }
        out.close();
        done(QUrl::fromLocalFile(path), {});
    }, std::move(progress), {.member = {}, .current = wanted});
}

}  // namespace edi_app
