// SPDX-License-Identifier: BSD-3-Clause
// TestWebServer (QML type, import edi.app.test): a web server on this computer for the From web address… cases. It
// serves files by path, can leave out their size, and can stop halfway through one until released, so a case sees a
// download while it runs. It can also answer nothing at all, and counts the answers the app closed before they ended.
#include <QCoreApplication>
#include <QFile>
#include <QList>
#include <QMap>
#include <QPointer>
#include <QQmlEngine>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <utility>

namespace {

class TestWebServer : public QObject {
    Q_OBJECT
    // Whether the answers state their size; without it a download cannot tell how far it is.
    Q_PROPERTY(bool sendsSize MEMBER sends_size_ NOTIFY sendsSizeChanged)
    // How many answers wait to be finished (release).
    Q_PROPERTY(int held READ held NOTIFY heldChanged)
    // How many requests under a stalled path wait without any answer.
    Q_PROPERTY(int stalled READ stalled NOTIFY heldChanged)
    // How many held or stalled answers the app closed before they ended.
    Q_PROPERTY(int dropped MEMBER dropped_ NOTIFY heldChanged)

   public:
    explicit TestWebServer(QObject* parent = nullptr) : QObject(parent) {
        connect(&server_, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket* socket = server_.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    if (!socket->canReadLine()) return;
                    const QString path = QString::fromLatin1(socket->readLine().split(' ').value(1));
                    socket->readAll();
                    answer(socket, path);
                });
                connect(socket, &QTcpSocket::disconnected, this, [this, socket] { closedEarly(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        server_.listen(QHostAddress::LocalHost);
    }

    // The address of `path` on this server.
    Q_INVOKABLE QString url(const QString& path) const {
        return QStringLiteral("http://127.0.0.1:%1%2").arg(server_.serverPort()).arg(path);
    }
    // Serves the file at `local` as `path`; false when it cannot be read.
    Q_INVOKABLE bool serveFile(const QString& path, const QString& local) {
        QFile file(local.startsWith(QLatin1String("file:")) ? QUrl(local).toLocalFile() : local);
        if (!file.open(QIODevice::ReadOnly)) return false;
        files_.insert(path, file.readAll());
        return true;
    }
    Q_INVOKABLE void serveText(const QString& path, const QString& text) { files_.insert(path, text.toUtf8()); }
    // Answers for `path` stop halfway until release.
    Q_INVOKABLE void hold(const QString& path) { holding_.append(path); }
    // Requests for paths starting with `prefix` get no answer, not even a status, until release.
    Q_INVOKABLE void stall(const QString& prefix) { stalling_.append(prefix); }
    // Removes the downloaded file at the local address `file`, as if it went after it was read; true when it did.
    Q_INVOKABLE bool removeLocal(const QString& file) { return QFile::remove(QUrl(file).toLocalFile()); }
    // Finishes every answer waiting, and holds nothing more.
    Q_INVOKABLE void release() {
        holding_.clear();
        stalling_.clear();
        for (const QPointer<QTcpSocket>& socket : std::exchange(quiet_, {}))
            if (socket) socket->disconnectFromHost();
        const auto waiting = std::exchange(waiting_, {});
        for (const Waiting& w : waiting)
            if (w.socket) finish(w.socket, w.rest);
        emit heldChanged();
    }
    int held() const { return static_cast<int>(waiting_.size()); }
    int stalled() const { return static_cast<int>(quiet_.size()); }

   signals:
    void sendsSizeChanged();
    void heldChanged();

   private:
    struct Waiting {
        QPointer<QTcpSocket> socket;
        QByteArray rest;
    };

    // A held or stalled answer whose connection the app closed: it is counted and no longer waits.
    void closedEarly(QTcpSocket* socket) {
        const auto before = waiting_.size() + quiet_.size();
        waiting_.removeIf([socket](const Waiting& w) { return w.socket == socket; });
        quiet_.removeIf([socket](const QPointer<QTcpSocket>& s) { return s == socket; });
        if (waiting_.size() + quiet_.size() == before) return;
        ++dropped_;
        emit heldChanged();
    }

    void answer(QTcpSocket* socket, const QString& path) {
        for (const QString& prefix : stalling_)
            if (path.startsWith(prefix)) {
                quiet_.append(socket);
                emit heldChanged();
                return;
            }
        const bool listing = path.endsWith(u'/') && !files_.contains(path);
        QByteArray body = files_.value(path);
        for (auto it = files_.cbegin(); listing && it != files_.cend(); ++it)
            if (it.key().startsWith(path) && !it.key().mid(path.size()).contains(u'/'))
                body += "<a href=\"" + it.key().mid(path.size()).toLatin1() + "\">x</a>\n";
        const bool found = files_.contains(path) || !body.isEmpty();
        QByteArray head = found ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 404 Not Found\r\n";
        if (!found) body.clear();
        if (sends_size_ || !found) head += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
        socket->write(head + "Connection: close\r\n\r\n");
        if (found && holding_.contains(path)) {
            const qsizetype half = body.size() / 2;
            socket->write(body.left(half));
            socket->flush();
            waiting_.append({socket, body.mid(half)});
            emit heldChanged();
            return;
        }
        finish(socket, body);
    }
    static void finish(QTcpSocket* socket, const QByteArray& rest) {
        socket->write(rest);
        socket->disconnectFromHost();
    }

    QTcpServer server_;
    QMap<QString, QByteArray> files_;
    QStringList holding_, stalling_;
    QList<Waiting> waiting_;
    QList<QPointer<QTcpSocket>> quiet_;
    int dropped_ = 0;
    bool sends_size_ = true;
};

void register_test_web_server() { qmlRegisterType<TestWebServer>("edi.app.test", 1, 0, "TestWebServer"); }
Q_COREAPP_STARTUP_FUNCTION(register_test_web_server)

}  // namespace

#include "test_download_server.moc"
