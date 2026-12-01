// SPDX-License-Identifier: BSD-3-Clause
#include "research_transport.hpp"

#include <QEventLoop>
#include <QHostInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace edi_app {

edi::research::Response research_get(const std::string& url, const edi::research::Limits& limits) {
    edi::research::Response out;
    const QUrl address(QString::fromStdString(url));
    if (address.scheme() != QLatin1String("https") || address.host().isEmpty()) {
        out.error = "Only HTTPS is read";
        return out;
    }
    // The core checked the name; the addresses it resolves to are checked here, before connecting.
    const auto host = QHostInfo::fromName(address.host());
    if (host.error() != QHostInfo::NoError || host.addresses().isEmpty()) {
        out.error = "The host name did not resolve";
        return out;
    }
    for (const auto& resolved : host.addresses())
        if (edi::research::private_address(resolved.toString().toStdString())) {
            out.error = "The host resolves to a private or internal address";
            return out;
        }
    QNetworkAccessManager manager;
    manager.setCookieJar(nullptr);
    QNetworkRequest request(address);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(limits.timeout_ms);
    request.setRawHeader("Accept", "text/html, text/plain, text/markdown;q=0.9, */*;q=0.1");
    QNetworkReply* reply = manager.get(request);
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    bool timed_out = false;
    QByteArray body;
    QObject::connect(&deadline, &QTimer::timeout, &loop, [&] {
        timed_out = true;
        reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        body += reply->read(static_cast<qint64>(limits.body_bytes) + 1 - body.size());
        if (body.size() > static_cast<qsizetype>(limits.body_bytes)) reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    deadline.start(limits.timeout_ms);
    if (!reply->isFinished()) loop.exec();
    const bool oversized = body.size() > static_cast<qsizetype>(limits.body_bytes);
    if (!oversized && !timed_out)
        body += reply->read(static_cast<qint64>(limits.body_bytes) + 1 - body.size());
    out.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    out.location = reply->header(QNetworkRequest::LocationHeader).toUrl().toString().toStdString();
    if (out.location.empty()) out.location = reply->rawHeader("Location").toStdString();
    out.content_type = reply->header(QNetworkRequest::ContentTypeHeader).toString().section(';', 0, 0).trimmed().toStdString();
    out.body = body.toStdString();
    if (timed_out || reply->error() == QNetworkReply::TimeoutError || reply->error() == QNetworkReply::OperationCanceledError) {
        // An abort for size is not a timeout: the core reads the first limit of bytes.
        if (!oversized) out.timed_out = true;
    } else if (reply->error() != QNetworkReply::NoError && out.status == 0) {
        out.error = reply->errorString().toStdString();
    }
    return out;  // the manager deletes the reply
}

}  // namespace edi_app
