// A cancelled query cannot publish through an index/preparation continuation.
#include <QTcpServer>
#include <QTcpSocket>

namespace {
auto observeQuerySignals(OnlineSearch& search) {
    std::vector<std::unique_ptr<QSignalSpy>> spies;
    const auto* meta = search.metaObject();
    for (int at = meta->methodOffset(); at < meta->methodCount(); ++at)
        if (meta->method(at).methodType() == QMetaMethod::Signal)
            spies.push_back(std::make_unique<QSignalSpy>(&search, meta->method(at)));
    return spies;
}

qsizetype queryReports(const std::vector<std::unique_ptr<QSignalSpy>>& spies) {
    qsizetype count = 0;
    for (const auto& spy : spies) count += spy->size();
    return count;
}

QStringList queryOptions(OnlineSearch& search, const QString& key) {
    return search.fields()->optionsAt(search.fields()->indexOfKey(key));
}

QJsonObject queryState(OnlineSearch& search) {
    return {{"rows", search.results()->rowCount()},
            {"total", search.total()},
            {"busy", search.busy()},
            {"searched", search.searched()},
            {"message", search.message()},
            {"detail", search.detail()},
            {"radiation", QJsonArray::fromStringList(queryOptions(search, "radiation"))},
            {"technique", QJsonArray::fromStringList(queryOptions(search, "technique"))}};
}

struct HeldQueryIndex {
    QTcpServer server;
    QPointer<QTcpSocket> client;
    int requests = 0;

    HeldQueryIndex() {
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            while (auto* socket = server.nextPendingConnection()) {
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket,
                                 [this, socket, headers = QByteArray{}]() mutable {
                    headers.append(socket->readAll());
                    if (!headers.contains("\r\n\r\n")) return;
                    if (!headers.startsWith("GET /index.json HTTP/")) {
                        socket->disconnectFromHost();
                        return;
                    }
                    client = socket;
                    ++requests;
                });
            }
        });
        need(server.listen(QHostAddress::LocalHost), "The held index listens on loopback");
    }

    void reply(const QByteArray& body) {
        if (!client) return;  // Cancellation can close the socket while the server is holding the reply.
        client->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                      QByteArray::number(body.size()) + "\r\n\r\n" + body);
        client->disconnectFromHost();
        client = nullptr;
    }
};

QJsonObject cancelledPreparedQuery(const QString& retirement) {
    QTemporaryDir temp;
    QFile index(completeOwnerCollection(temp.filePath("source")) + "/index.json");
    need(index.open(QIODevice::ReadOnly), "The held success uses a real indexed collection");
    const auto body = index.readAll();
    HeldQueryIndex http;
    OnlineSourcesModel sources;
    sources.add();
    const auto id = sources.sources().last().id;
    const auto base = QString("http://127.0.0.1:%1").arg(http.server.serverPort());
    sources.setKinds(id, {"data"});
    sources.setUrl(id, base);
    OnlineSearch search(&sources);
    search.setKind("data");
    search.setSourceId(id);
    QueryTransportWitness witness{&search, base, {}};
    const auto finished = [&] {
        turn();  // Include Qt's deferred reply deletion before taking the receipt.
        return witness.pending.expired();
    };
    realQueryTransport = &witness;
    const auto stop = qScopeGuard([] { realQueryTransport = nullptr; observingCanceledWrite = false; });
    const auto spies = observeQuerySignals(search);
    search.prepare();
    pumpUntil([&] { return http.requests == 1; }, "Prepare reaches a real held HTTP request");
    need(!witness.pending.expired(), "The real index is still waiting for its reply");
    if (retirement == "cancel")
        need(cancelOwnedLoads(&search), "The actual query producer exposes its cancel entry");
    else
        search.reset();
    const auto before = queryState(search);
    need(queryOptions(search, "radiation").isEmpty() && queryOptions(search, "technique").isEmpty(),
         "The cancelled query has no indexed choices before release");
    const auto reports = queryReports(spies);
    operationWriteCalls = 0;
    observingCanceledWrite = true;
    http.reply(body);
    pumpUntil(finished,
              "The real transport has released the cancelled request and callback");
    observingCanceledWrite = false;
    const QJsonObject cancelled{{"reports", queryReports(spies) - reports},
                                {"writes", operationWriteCalls.load()},
                                {"stateUnchanged", queryState(search) == before},
                                {"lateCallbacks", *witness.delivered}};

    search.prepare();
    pumpUntil([&] { return http.requests == 2; },
              "A fresh Prepare requests the index instead of reusing the cancelled reply");
    http.reply(body);
    pumpUntil(finished, "The fresh index reply reaches its callback");
    need(*witness.delivered == 1 && queryOptions(search, "radiation") == QStringList{"neutron"} &&
             queryOptions(search, "technique") == QStringList{"powder constant wavelength"},
         "The same reply on a live request publishes its Radiation and Technique choices");
    return cancelled;
}

QJsonObject queryOwner(const QString& source, const QStringList& spec) {
    Q_UNUSED(source);
    need(spec.size() == 5,
         "A query declares preparation/search, cancellation, completion order and old outcome");
    const auto entry = spec[1], retirement = spec[2], order = spec[3];
    const bool oldSuccess = spec[4] == "success";
    if (entry == "prepare" && oldSuccess && (retirement == "cancel" || retirement == "reset"))
        return cancelledPreparedQuery(retirement);
    QTemporaryDir temp;
    Session session(nullptr);
    const auto originalSource = completeOwnerCollection(temp.filePath("original-source"));
    const auto id = configureOwnerCollection(session, originalSource);
    const auto freshSource = completeOwnerCollection(temp.filePath("fresh-source"));
    operationFetches.clear();
    holdOperationFetch = true;
    holdOperationIndex = true;
    struct ResetQueryTransport {
        ~ResetQueryTransport() {
            holdOperationFetch = false;
            holdOperationIndex = false;
            observingCanceledWrite = false;
        }
    } reset;
    session.onlineSources()->setUrl(id, QUrl::fromLocalFile(freshSource).toString());
    OnlineSearch search(session.onlineSources());
    search.setKind("data");
    search.setSourceId(id);
    const auto querySignals = observeQuerySignals(search);
    const auto reports = [&] { return queryReports(querySignals); };
    const auto state = [&] { return queryState(search); };
    if (entry == "prepare")
        search.prepare();
    else
        search.search();
    const auto older = operationFetches.size();
    need(older > 0, "The uncached real source reaches an actual held index transport");
    if (retirement == "cancel")
        need(cancelOwnedLoads(&search), "The actual query producer exposes its cancel entry");
    else if (retirement == "reset")
        search.reset();
    else {
        need(retirement == "newer", "The query retirement is an enumerated public operation");
        search.setField("name", "independent-impossible-current-name");
        search.search();
    }
    const auto afterRetirement = state();
    const auto before = reports();
    operationWriteCalls = 0;
    observingCanceledWrite = true;
    const auto deliver = [&](std::size_t at, bool success) {
        if (!operationFetches[at].done) return;
        const bool exists = QFileInfo(operationFetches[at].url.toLocalFile()).isFile();
        finishOperationFetch(at, success && exists);
    };
    bool currentStayedStable = true, neverPublishedOlderRows = true;
    if (retirement == "newer" && order == "new-first" && operationFetches.size() > older) {
        for (std::size_t at = older; at < operationFetches.size(); ++at) deliver(at, true);
        const auto current = state();
        for (std::size_t at = 0; at < older; ++at) deliver(at, oldSuccess);
        currentStayedStable = state() == current;
    } else {
        for (std::size_t at = 0; at < older; ++at)
            deliver(at,
                    retirement == "newer" && operationFetches.size() == older ? true : oldSuccess);
        neverPublishedOlderRows = search.results()->rowCount() == 0;
        for (std::size_t at = older; at < operationFetches.size(); ++at) deliver(at, true);
    }
    observingCanceledWrite = false;
    return {{"reports", reports() - before},
            {"writes", operationWriteCalls.load()},
            {"stateUnchanged", state() == afterRetirement},
            {"currentStayedStable", currentStayedStable},
            {"neverPublishedOlderRows", neverPublishedOlderRows},
            {"rows", search.results()->rowCount()},
            {"searched", search.searched()},
            {"coalesced", operationFetches.size() == older}};
}
}  // namespace
