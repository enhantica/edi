// SPDX-License-Identifier: BSD-3-Clause
// A receiver may drop the request, and the services it came from, inside any of the request's
// callbacks.
//
// edi_assistant_ui_tests runs these cases after its own.
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QtTest/QtTest>
#include <algorithm>
#include <memory>

#include "connection_services.hpp"

using namespace edi::assistant::native;

namespace {
constexpr qsizetype kLimit = qsizetype{1024} * 1024;

// Answers every request with `size` bytes, in pieces from the event loop or in one write.
class Server {
   public:
    QTcpServer server;
    int open = 0;
    Server(qsizetype size, bool pieces) {
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this, size, pieces] {
            auto* socket = server.nextPendingConnection();
            ++open;
            QObject::connect(socket, &QTcpSocket::disconnected, &server, [this] { --open; });
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, size, pieces] {
                if (!socket->readAll().contains("\r\n\r\n")) return;
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(size) +
                              "\r\n\r\n");
                if (!pieces) {
                    socket->write(QByteArray(size, 'x'));
                    return;
                }
                auto left = std::make_shared<qsizetype>(size);
                auto* timer = new QTimer(socket);
                QObject::connect(timer, &QTimer::timeout, socket, [socket, timer, left] {
                    if (socket->state() != QAbstractSocket::ConnectedState) {
                        timer->stop();
                        return;
                    }
                    const auto part = std::min<qsizetype>(*left, qsizetype{64} * 1024);
                    socket->write(QByteArray(part, 'x'));
                    *left -= part;
                    if (*left == 0) timer->stop();
                });
                timer->start(0);
            });
        });
        if (!server.listen(QHostAddress::LocalHost)) qFatal("The local test server did not start");
    }
    QUrl url() const {
        return QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));
    }
};

struct Receiver {
    ProductionServices services = production_services();
    std::unique_ptr<HttpOperation> operation;
    qsizetype read = 0;
};
}  // namespace

class ConnectionServicesTests : public QObject {
    Q_OBJECT
   private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void dropped_in_a_callback_data() {
        QTest::addColumn<QString>("place");
        QTest::addColumn<qsizetype>("size");
        QTest::addColumn<bool>("pieces");
        QTest::newRow("over the limit, in pieces") << "data" << 2 * kLimit << true;
        QTest::newRow("over the limit, at once") << "data" << 2 * kLimit << false;
        QTest::newRow("headers") << "headers" << kLimit << true;
        QTest::newRow("finished") << "finished" << qsizetype{1000} << false;
    }
    void dropped_in_a_callback() {
        QFETCH(QString, place);
        QFETCH(qsizetype, size);
        QFETCH(bool, pieces);
        Server server(size, pieces);
        auto receiver = std::make_shared<Receiver>();
        int drops = 0, late = 0;
        const auto drop = [&] {
            ++drops;
            receiver.reset();
        };
        HttpCallbacks callbacks;
        callbacks.headers = [&](int status, const HttpHeaders&) {
            QVERIFY2(status == 200, "The server's own status arrives");
            if (place == "headers") drop();
        };
        callbacks.data = [&](const QByteArray& bytes) {
            if (!receiver) {
                ++late;
                return;
            }
            receiver->read += bytes.size();
            if (place == "data" && receiver->read > kLimit) drop();
        };
        callbacks.finished = [&](HttpFailure failure) {
            if (!receiver) {
                ++late;
                return;
            }
            QVERIFY2(failure == HttpFailure::none, "The answer ends without a failure");
            QVERIFY2(receiver->read == size, "Every byte of the answer arrived first");
            drop();
        };
        receiver->operation = receiver->services.dependencies.request(
            HttpRequest{HttpMethod::get, server.url(), {}, {}, 0, 5000}, callbacks);
        QVERIFY2(QTest::qWaitFor([&] { return drops == 1; }),
                 "The receiver drops the request once, where the case says");
        QVERIFY2(QTest::qWaitFor([&] { return server.open == 0; }),
                 "The services are gone soon after: their connection is closed");
        QVERIFY2(late == 0, "A receiver that is gone is not called again");
    }
};

int connection_services_tests(int argc, char** argv) {
    ConnectionServicesTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "connection_services_tests.moc"
