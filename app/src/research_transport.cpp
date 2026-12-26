// SPDX-License-Identifier: BSD-3-Clause
#include "research_transport.hpp"

#include <QDeadlineTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QHostInfo>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSslConfiguration>
#include <QTimer>
#include <QUrl>

namespace edi_app {
namespace {

class HostLookupLoop final : public QEventLoop {
    Q_OBJECT

public:
    QHostInfo result;

public slots:
    void resolved(const QHostInfo& host) {
        result = host;
        quit();
    }
};

edi::research::Response get_from_peer(const QUrl& address, const QHostAddress& peer,
                                     const edi::research::Limits& limits, const QDeadlineTimer& budget) {
    edi::research::Response out;
    QNetworkAccessManager manager;
    manager.setProxy(QNetworkProxy::NoProxy);
    manager.setCookieJar(nullptr);
    // The socket connects to the checked address. HTTP and TLS still identify the catalogued host.
    auto peer_url = address;
    peer_url.setHost(peer.toString());
    QNetworkRequest request(peer_url);
    request.setPeerVerifyName(address.host());
    request.setRawHeader("Host", QUrl::toAce(address.host()));
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    auto tls = request.sslConfiguration();
    tls.setPeerVerifyMode(QSslSocket::VerifyPeer);
    request.setSslConfiguration(tls);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setRawHeader("Accept", "text/html, text/plain, text/markdown;q=0.9, */*;q=0.1");
    if (budget.hasExpired()) {
        out.timed_out = true;
        return out;
    }
    QNetworkReply* reply = manager.get(request);
    reply->setReadBufferSize(static_cast<qint64>(limits.body_bytes) + 1);
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    deadline.setTimerType(Qt::PreciseTimer);
    bool timed_out = false;
    QByteArray body;
    QObject::connect(&deadline, &QTimer::timeout, &loop, [&] {
        timed_out = true;
        reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        body += reply->read(static_cast<qint64>(limits.body_bytes) + 1 - body.size());
        // Stopped after this read has returned: aborting inside it leaves Qt's socket to read from a closed device.
        if (body.size() > static_cast<qsizetype>(limits.body_bytes))
            QMetaObject::invokeMethod(reply, &QNetworkReply::abort, Qt::QueuedConnection);
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    if (!reply->isFinished()) {
        deadline.start(static_cast<int>(budget.remainingTime()));
        loop.exec();
    }
    timed_out = timed_out || budget.hasExpired();
    if (body.size() <= static_cast<qsizetype>(limits.body_bytes) && !timed_out && reply->isOpen())
        body += reply->read(static_cast<qint64>(limits.body_bytes) + 1 - body.size());
    out.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    out.location = reply->header(QNetworkRequest::LocationHeader).toUrl().toString().toStdString();
    if (out.location.empty()) out.location = reply->rawHeader("Location").toStdString();
    out.content_type = reply->header(QNetworkRequest::ContentTypeHeader).toString().section(';', 0, 0).trimmed().toStdString();
    out.body = body.toStdString();
    if (timed_out || reply->error() == QNetworkReply::TimeoutError) {
        out.timed_out = true;
    } else if (reply->error() != QNetworkReply::NoError && out.status == 0) {
        out.error = reply->errorString().toStdString();
    }
    return out;  // the manager deletes the reply
}

}  // namespace

edi::research::Response research_get(const std::string& url, const edi::research::Limits& limits) {
    const QDeadlineTimer budget(limits.timeout_ms, Qt::PreciseTimer);
    edi::research::Response out;
    const QUrl address(QString::fromStdString(url));
    if (address.scheme() != QLatin1String("https") || address.host().isEmpty()) {
        out.error = "Only HTTPS is read";
        return out;
    }
    const auto remaining = budget.remainingTime();
    if (remaining <= 0) {
        out.timed_out = true;
        return out;
    }
    HostLookupLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    deadline.setTimerType(Qt::PreciseTimer);
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    deadline.start(static_cast<int>(remaining));
    const auto lookup = QHostInfo::lookupHost(address.host(), &loop, SLOT(resolved(QHostInfo)));
    loop.exec();
    if (!deadline.isActive() || budget.hasExpired()) {
        QHostInfo::abortHostLookup(lookup);
        out.timed_out = true;
        return out;
    }
    deadline.stop();
    const auto peers = loop.result.addresses();
    if (loop.result.error() != QHostInfo::NoError || peers.isEmpty()) {
        out.error = "The host name did not resolve";
        return out;
    }
    for (const auto& peer : peers) {
        if (edi::research::private_address(peer.toString().toStdString())) {
            out.error = "The host resolves to a private or internal address";
            return out;
        }
    }
    for (const auto& peer : peers) {
        out = get_from_peer(address, peer, limits, budget);
        if (out.timed_out || out.error.empty()) break;
    }
    return out;
}

}  // namespace edi_app

#include "research_transport.moc"
