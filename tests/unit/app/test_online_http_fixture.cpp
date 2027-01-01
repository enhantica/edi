// SPDX-License-Identifier: BSD-3-Clause
// Replay discovery in the Qt test binary and route pinned payloads to loopback.
// The app still handles discovery, selection, downloading and importing.
#include "online_search.hpp"
#include "online_sources.hpp"
#include "session.hpp"
#include "collection_examples.hpp"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDirIterator>
#include "project_view_model.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QQueue>
#include <QUrlQuery>
#include <QVariantMap>
#include <QTimer>
#include <QtQml/qqml.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace {
struct NetworkSlot {
    using Member = QNetworkAccessManager* edi_app::OnlineSearch::*;
    friend Member onlineNetwork(NetworkSlot);
};

// Explicit instantiations are exempt from access checking. Keep this adapter
// limited to the transport slot so the app API need not expose test injection.
template<class Slot, typename Slot::Member member>
struct TestAccess {
    friend typename Slot::Member onlineNetwork(Slot) { return member; }
};
template struct TestAccess<NetworkSlot, &edi_app::OnlineSearch::network_>;

struct ExampleSlot {
    using Member = QNetworkAccessManager* edi_app::CollectionExamples::*;
    friend Member exampleNetwork(ExampleSlot);
};
template<class Slot, typename Slot::Member member>
struct ExampleAccess { friend typename Slot::Member exampleNetwork(Slot) { return member; } };
template struct ExampleAccess<ExampleSlot, &edi_app::CollectionExamples::network_>;
struct SessionSlot {
    using Member = edi_app::CollectionExamples* edi_app::Session::*;
    friend Member sessionExamples(SessionSlot);
};
template<class Slot, typename Slot::Member member>
struct SessionAccess { friend typename Slot::Member sessionExamples(Slot) { return member; } };
template struct SessionAccess<SessionSlot, &edi_app::Session::collection_examples_>;

struct Response {
    int status;
    QByteArray body;
    int error = 0;
    bool deferred = false;
};

class ScriptedReply final : public QNetworkReply {
public:
    ScriptedReply(const QNetworkRequest& request, Response response, QObject* parent)
        : QNetworkReply(parent), body_(std::move(response.body)) {
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, response.status);
        open(QIODevice::ReadOnly);
        status_ = response.status; error_ = response.error;
        if (!response.deferred) QTimer::singleShot(0, this, [this] { finish(); });
    }

    void finish() {
            if (isFinished()) return;
            const int status = status_, error = error_;
            if (error)
                setError(static_cast<NetworkError>(error), QStringLiteral("fixture transport unavailable"));
            else if (status == 503)
                setError(ServiceUnavailableError, QStringLiteral("fixture service unavailable"));
            else if (status == 404)
                setError(ContentNotFoundError, QStringLiteral("fixture file absent"));
            else if (status != 200)
                setError(ProtocolFailure, QStringLiteral("unexpected fixture request"));
            setFinished(true);
            if (!body_.isEmpty()) emit readyRead();
            emit finished();
    }

    void abort() override {}
    qint64 bytesAvailable() const override { return body_.size() + QNetworkReply::bytesAvailable(); }

private:
    qint64 readData(char* destination, qint64 capacity) override {
        if (body_.isEmpty()) return -1;
        const auto size = std::min(capacity, static_cast<qint64>(body_.size()));
        std::memcpy(destination, body_.constData(), static_cast<std::size_t>(size));
        body_.remove(0, size);
        return size;
    }
    QByteArray body_;
    int status_ = 200, error_ = 0;
};

class ScriptedNetwork final : public QNetworkAccessManager {
public:
    using QNetworkAccessManager::QNetworkAccessManager;
    QQueue<Response> responses;
    QStringList requests;
    QList<QPointer<ScriptedReply>> held;
    bool separateJournalResponse = false;

protected:
    QNetworkReply* createRequest(Operation operation, const QNetworkRequest& request,
                                 QIODevice*) override {
        requests.append(request.url().toString());
        if (separateJournalResponse && request.url().path().endsWith(QStringLiteral("/journal-abbreviations.json")))
            return new ScriptedReply(request, Response{200, R"({"abbreviations":{}})"}, this);
        const auto response = operation == GetOperation && !responses.isEmpty()
            ? responses.dequeue() : Response{500, {}};
        auto* reply = new ScriptedReply(request, response, this);
        if (response.deferred) held.append(reply);
        return reply;
    }
};

// Record each concrete completion object's lifetime. A continuation may copy the callback, but
// it must call a live copy. The expired path checks the address before reading any member.
class ObservedWebCompletion {
public:
    using Done = edi_app::CollectionExamples::FilesDone;
    explicit ObservedWebCompletion(Done done) : done_(std::move(done)) { live_.insert(this); }
    ObservedWebCompletion(const ObservedWebCompletion& other) : done_(other.done_) { live_.insert(this); }
    ~ObservedWebCompletion() { live_.remove(this); }

    void operator()(std::shared_ptr<const edi_app::ScanFiles> files, const QString& error) const {
        if (!live_.contains(this)) {
            ++expired_calls_;
            return;
        }
        done_(std::move(files), error);
    }

    static int expiredCalls() { return expired_calls_; }

private:
    inline static QSet<const ObservedWebCompletion*> live_;
    inline static int expired_calls_ = 0;
    Done done_;
};

class OnlineHttpFixture final : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    Q_INVOKABLE void fetchWebFolder(edi_app::Session* session, const QString& address) {
        auto* examples = session->*sessionExamples(SessionSlot{});
        const QPointer<OnlineHttpFixture> self(this);
        examples->fetchWebFiles(address, ObservedWebCompletion([self, address](
            const std::shared_ptr<const edi_app::ScanFiles>& files, const QString& error) {
            if (!self) return;
            QVariantMap bodies;
            if (files) {
                for (const auto& [name, bytes] : files->bytes)
                    bodies.insert(QString::fromStdString(name), QString::fromStdString(bytes));
            }
            self->web_folder_results_.append(QVariantMap{
                {QStringLiteral("address"), address}, {QStringLiteral("error"), error},
                {QStringLiteral("files"), bodies}});
        }));
    }

    Q_INVOKABLE QVariantList webFolderResults() const { return web_folder_results_; }
    Q_INVOKABLE int expiredWebCallbacks() const { return ObservedWebCompletion::expiredCalls(); }

    Q_INVOKABLE bool attach(edi_app::OnlineSearch* search) {
        if (!search || search->busy()) return false;
        auto*& transport = search->*onlineNetwork(NetworkSlot{});
        if (transport) return transport == network_;
        network_ = new ScriptedNetwork(search);
        transport = network_;
        return true;
    }

    // Keep the resolved GitHub path (including the commit) on the wire, and
    // substitute only the origin so the worker can reach the fixture server.
    Q_INVOKABLE bool routeGitHubPayload(edi_app::OnlineSearch* search, int row, const QUrl& expected,
                                        const QUrl& loopback) {
        if (!search || search->busy() || loopback.scheme() != QStringLiteral("http") ||
            loopback.host() != QStringLiteral("127.0.0.1") || loopback.port() < 1)
            return false;
        auto* results = search->results();
        const auto* entry = results->at(row);
        if (!entry || entry->files.size() != 1 || QUrl(QString::fromStdString(entry->files.front().path)) != expected)
            return false;
        auto entries = results->entries();
        QUrl routed = loopback;
        routed.setPath(expected.path(QUrl::FullyEncoded), QUrl::StrictMode);
        entries.at(static_cast<std::size_t>(row)).files.front().path = routed.toString(QUrl::FullyEncoded).toStdString();
        results->assign(std::move(entries));
        return true;
    }

    Q_INVOKABLE void separateJournalResponse() { network_->separateJournalResponse = true; }

    Q_INVOKABLE bool attachExamples(edi_app::Session* session, bool replaceStartup = false) {
        if (!session) return false;
        auto* examples = session->*sessionExamples(SessionSlot{});
        auto*& transport = examples->*exampleNetwork(ExampleSlot{});
        if (example_network_) return transport == example_network_;
        if (transport && (!replaceStartup || dynamic_cast<ScriptedNetwork*>(transport))) return false;
        example_network_ = new ScriptedNetwork(examples);
        transport = example_network_;
        return true;
    }
    // A checkout build may have only a file: collection by design. These fixtures
    // need the ordered release endpoints to exercise response and retry behavior.
    Q_INVOKABLE void useReleaseCollectionLocations(edi_app::Session* session) {
        auto* model = session->onlineSources();
        auto& sources = const_cast<QList<edi_app::OnlineSourcesModel::Source>&>(model->sources());
        for (auto& source : sources) {
            if (source.id != QStringLiteral("cod")) source.override.clear();
            if (source.id == QStringLiteral("easydiffraction") && QUrl(source.url).isLocalFile()) {
                source.url = QStringLiteral("https://raw.githubusercontent.com/enhantica/edi-data/main");
                source.mirrors = {QStringLiteral("https://data.easydiffraction.org")};
            }
        }
        emit model->sourcesChanged();
    }
    // The app test step replaces COD by a folder of this checkout. A case that scripts the COD service asks it at its own
    // address; the scripted network answers.
    Q_INVOKABLE void useCodService(edi_app::Session* session) {
        auto* model = session->onlineSources();
        auto& sources = const_cast<QList<edi_app::OnlineSourcesModel::Source>&>(model->sources());
        for (auto& source : sources)
            if (source.id == QStringLiteral("cod")) source.override.clear();
        emit model->sourcesChanged();
    }
    Q_INVOKABLE void exampleLocations(edi_app::Session* session, const QUrl& bundled) {
        auto* model = session->onlineSources();
        auto& sources = const_cast<QList<edi_app::OnlineSourcesModel::Source>&>(model->sources());
        for (auto& source : sources) {
            if (source.id == QStringLiteral("easydiffraction")) {
                source.override.clear();
                source.url = QStringLiteral("https://collection.invalid");
                source.mirrors = {bundled.toString()};
            } else source.enabled = false;
        }
        emit model->sourcesChanged();
    }
    Q_INVOKABLE bool exampleKnown(edi_app::Session* session, const QString& id) const {
        return (session->*sessionExamples(SessionSlot{}))->knows(id);
    }
    Q_INVOKABLE void clearExamples() {
        example_network_->requests.clear();
        example_network_->responses.clear();
        example_network_->held.clear();
    }
    Q_INVOKABLE void exampleText(int status, const QString& text, bool deferred = false) {
        example_network_->responses.enqueue({status, text.toUtf8(), 0, deferred});
    }
    Q_INVOKABLE bool exampleFile(int status, const QUrl& url, bool deferred = false) {
        QFile file(url.toLocalFile());
        if (!file.open(QIODevice::ReadOnly)) return false;
        example_network_->responses.enqueue({status, file.readAll(), 0, deferred});
        return true;
    }
    Q_INVOKABLE bool releaseExample(int index) {
        if (index < 0 || index >= example_network_->held.size() || !example_network_->held[index]) return false;
        example_network_->held[index]->finish();
        return true;
    }
    Q_INVOKABLE QStringList exampleRequests() const { return example_network_->requests; }
    Q_INVOKABLE bool enqueueFile(int status, const QUrl& url, bool deferred = false) {
        QFile file(url.toLocalFile());
        if (!file.open(QIODevice::ReadOnly)) return false;
        network_->responses.enqueue({status, file.readAll(), 0, deferred});
        return true;
    }

    Q_INVOKABLE qint64 fileBytes(const QUrl& url) const {
        return QFileInfo(url.toLocalFile()).size();
    }
    Q_INVOKABLE QStringList stagingDirectories(const QUrl& root) const {
        return QDir(root.toLocalFile()).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
    }
    Q_INVOKABLE bool writableWorkingFiles(edi_app::Session* session) const {
        if (!session || !session->project()) return false;
        const QString root = session->project()->path();
        if (!QFileInfo(root).isDir()) return false;
        bool observed = false;
        QDirIterator files(root, QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const QFileInfo file(files.next());
            if (file.suffix() != QStringLiteral("edi")) continue;
            observed = true;
            const auto permissions = file.permissions();
            if (!(permissions & QFileDevice::ReadOwner) || !(permissions & QFileDevice::WriteOwner)) return false;
        }
        return observed;
    }

    Q_INVOKABLE bool finishRemoval(QObject* removed) {
        const QPointer<QObject> original(removed);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return original.isNull();
    }

    Q_INVOKABLE void clear() {
        network_->requests.clear();
        network_->responses.clear();
        network_->held.clear();
    }

    Q_INVOKABLE void enqueue(int status, const QString& body, bool deferred = false) {
        network_->responses.enqueue({status, body.toUtf8(), 0, deferred});
    }

    Q_INVOKABLE bool release(int index) {
        if (index < 0 || index >= network_->held.size() || !network_->held[index]) return false;
        network_->held[index]->finish();
        return true;
    }
    Q_INVOKABLE void enqueueError(int status, int error) {
        network_->responses.enqueue({status, {}, error});
    }

    Q_INVOKABLE QStringList requests() const { return network_->requests; }

    Q_INVOKABLE QVariantMap query(const QString& url) const {
        QVariantMap values;
        for (const auto& pair : QUrlQuery(QUrl(url)).queryItems(QUrl::FullyDecoded))
            values.insert(pair.first, pair.second);
        return values;
    }

private:
    QPointer<ScriptedNetwork> network_;
    QPointer<ScriptedNetwork> example_network_;
    QVariantList web_folder_results_;
};
}

static void registerOnlineHttpFixture() {
    qmlRegisterSingletonType<OnlineHttpFixture>("EdiOnlineHttpFixture", 1, 0, "OnlineHttpFixture",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new OnlineHttpFixture; });
}
Q_COREAPP_STARTUP_FUNCTION(registerOnlineHttpFixture)

#include "test_online_http_fixture.moc"
