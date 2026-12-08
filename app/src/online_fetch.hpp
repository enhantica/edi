// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QUrl>

#include <cstdint>
#include <functional>
#include <string>

#include "edi/online_fetch.hpp"

class QNetworkAccessManager;

namespace edi_app {

/// Transfer counts; an unknown expected size is negative.
using FetchProgress = std::function<void(qint64 received, qint64 total)>;

/// A fetch's outcome: the bytes, else an error and whether the host or file could not be reached at all (as
/// opposed to answering with a refusal), which is what offers an alternative source (ADR-0068).
using FetchDone = std::function<void(const QByteArray& bytes, const QString& error, bool unreachable)>;

/// Read `url`: a local file or folder path on the next event-loop turn (so every source has one asynchronous
/// shape), or http(s) through `manager`, created on first use under `owner`. A missing local file counts as
/// unreachable, the offline stand-in for a host that does not answer. Optional progress
/// reports transfer bytes; callbacks stop when owner is destroyed.
void fetch_url(QObject* owner, QNetworkAccessManager*& manager, const QUrl& url, const FetchDone& done,
               const FetchProgress& progress = {});

/// `base` joined with a relative `path`: a URL stays a URL, a bare folder becomes a file URL.
QUrl joined_url(const QString& base, const QString& path);

/// `path` from the first of `bases` that serves it: the next location is tried only when the one before was
/// unavailable (an outage, by class), never for an answer such as a 404; `done` gets the last failure, unreachable
/// only when every location was.
void fetch_from(QObject* owner, QNetworkAccessManager*& manager, const QStringList& bases, const QString& path, const FetchDone& done,
                const FetchProgress& progress = {});

#ifndef Q_OS_WASM
/// The file at `url` written to `path` as it arrives, at most `limit` bytes (edi::online::FileTransport). Blocks; for
/// a worker thread, never the GUI thread. The browser has none: it reads a whole file in memory, within its bound.
edi::online::FileReply download_to_file(const std::string& url, const std::string& path, std::uint64_t limit);
#endif

/// Why `bytes` is not the file the index describes: a size other than `expected_bytes` (when not negative) or a
/// SHA-256 other than `sha256` (when given). Empty when the content agrees or the index states neither.
QString content_problem(const QByteArray& bytes, long long expected_bytes, const QString& sha256, const QString& name);

}  // namespace edi_app
