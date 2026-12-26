// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_WEB_FILES_HPP
#define EDI_APP_WEB_FILES_HPP

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>
#include <memory>
#include <vector>

namespace edi_app {

// ADR-0023: the browser's file access. In the browser the app's files live in memory. Opening a project asks
// the browser for a folder (a directory upload) and copies its files into memory, then the app opens it as
// the desktop opens a folder; saving writes the project into memory and hands its .zip archive to the browser
// as a download, since a page cannot write a folder on the user's disk. Data files are asked for the same
// way. On the desktop `available` is false and the app keeps its folder and file dialogs.
//
// An upload's copies stay in memory while something holds them (WebUpload): the answer's signal, then each load or
// dialog that still reads them (heldBy, holdWhile). An answer nobody takes, a declined choice and a refused load
// so leave nothing behind.
class WebUpload;
using WebUploads = std::vector<std::shared_ptr<WebUpload>>;

class WebFiles : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool available READ available CONSTANT)

   public:
    explicit WebFiles(QObject* parent = nullptr) : QObject(parent) {}

    static bool available();
    /// Whether `path` is a file the user picked in the browser: gone with its tab, so never to be linked.
    static bool holds(const QString& path);

    // A request (openProject, openFiles) returns its id, and its one answer carries it: projectOpened or
    // filesOpened, failed, or cancelled. One request is active at a time, as the browser shows one file chooser:
    // a new request cancels the active one, and an answer that arrives for a request no longer active is dropped.
    // Callers act only on their own id.

    // Asks the browser for a project folder and copies it into memory; answers with projectOpened (the project
    // directory in it).
    Q_INVOKABLE int openProject();
    /// Upload a dataset folder; answers with folderOpened for the chosen folder in memory.
    Q_INVOKABLE int openDatasetFolder();
    // The browser has copied `count` files of request `request`'s folder, or the choice was cancelled (called from
    // the page's script).
    static void folderCopied(int request, int count);
    static void folderCancelled(int request);
    // A file of the chosen folder, `name` of `bytes`, is over the web app's bound: the folder is refused before any
    // file is read.
    static void folderRefused(int request, const QString& name, qint64 bytes);
    // Asks the browser for data files (`accept`: the input's filter, e.g. ".edi"), one or `multiple`; answers with
    // filesOpened (the files, copied into memory).
    Q_INVOKABLE int openFiles(const QString& accept, bool multiple);
    // The uploads `files` (or folders) belong to, for a reader to hold past the answer's signal. Files of no upload,
    // such as the user's own, give none.
    static WebUploads heldBy(const QList<QUrl>& files);
    // Holds the uploads of `files` while both a dialog asking about them and the page that opened it live.
    Q_INVOKABLE static void holdWhile(QObject* dialog, QObject* page, const QList<QUrl>& files);
    // `path` is attached to a problem report, which reads it later: it alone outlives its upload, until a report names
    // a file of another upload.
    static void keepReported(const QString& path);
    // Takes `directory`, where an upload's files are written, as an upload held by the caller.
    static std::shared_ptr<WebUpload> adopt(const QString& directory);
    // Answers a request with an upload's files or dataset folder, and lets the upload go unless a receiver holds it.
    void deliverFiles(int request, std::shared_ptr<WebUpload> upload, const QList<QUrl>& files);
    void deliverFolder(int request, std::shared_ptr<WebUpload> upload, const QString& folder);
    // A new, empty directory in memory to save a project named `name` into.
    Q_INVOKABLE QUrl saveLocation(const QString& name);
    // Packs the project directory into `<directory name>.zip` and hands it to the browser to download.
    Q_INVOKABLE bool downloadProject(const QString& directory);
    // Hands `data` to the browser to download as `name`. False on the desktop. `handed`, when given, is told once
    // whether the browser's save chooser got the file (true), or the user declined the click it waited for (false):
    // only then may the caller say the file was saved. A download whose `wanted` says no by its turn is dropped.
    static bool download(const QByteArray& data, const QString& name, std::function<void(bool handed)> handed = {},
                         std::function<bool()> wanted = {});
    // A file of the app's site, by its path relative to the page (the report's chart libraries, which the site
    // carries so the app does not). Empty when it cannot be read, and on the desktop.
    static QByteArray siteFile(const QString& path);

    // The archive format, on every platform (the unit tier proves it natively). `pack` stores every file
    // under `directory`, with paths relative to its parent: one top-level folder named as the directory, made by
    // the unzip tool from those paths, as no folder entry is stored. Files are stored rw-r--r--.
    static QByteArray pack(const QString& directory);
    // The project archive a place named `name` holds: a NeXus project when the name ends in .h5 (ADR-0130), else `pack`'s
    // .zip. Throws the core's IoError.
    static QByteArray packAs(const QString& directory, const QString& name);
    // In the browser, refuses (the core's IoError) when a member a stored or saved copy of `directory` holds, or all of
    // them together, is larger than the web app reads whole, before any of it is read; elsewhere it does nothing.
    static void requireMembersBounded(const QString& directory);
    // An archive of the given files, each stored under its path (e.g. reports/<name>.html), in the order given.
    static QByteArray packFiles(const QList<QPair<QString, QByteArray>>& files);
    // Unpacks `archive` into the empty directory `target` and returns the project directory in it — the one
    // holding project.edi, at the top or in the one top-level folder — or an empty string with `error` set.
    // An entry whose path climbs out of `target` (a `..` component) refuses the whole archive; Qt's reader itself
    // drops a leading `/` or `../`.
    static QString unpack(const QByteArray& archive, const QString& target, QString& error);
    // The project directory in `root`: `root` itself when it holds project.edi, else its one folder that does;
    // otherwise an empty string with `error` set.
    static QString projectIn(const QString& root, QString& error);

   signals:
    void projectOpened(int request, const QUrl& directory);
    void folderOpened(int request, const QUrl& directory);
    void filesOpened(int request, const QList<QUrl>& files);
    // `request` is 0 for a failure outside a request (a download).
    void failed(int request, const QString& message);
    void cancelled(int request);

   private:
    // A new directory under the app's temporary space in memory.
    static QString freshDirectory(const QString& kind);
    // Starts a request, cancelling the active one; zero refuses if cancellation
    // deleted the receiver or admitted a newer request, or IDs are exhausted.
    int begin();
    // Ends `request` if it is the active one; false when it is not (superseded or already answered).
    bool finish(int request);
    int openFolder(bool datasets);
    void answerFolder(int request, int count);

    int m_active = 0;
    int m_last = 0;
    struct FolderRequest {
        QString root;
        std::shared_ptr<WebUpload> upload;
        bool datasets = false;
    };
    QHash<int, FolderRequest> m_folders;
};

}  // namespace edi_app

#endif  // EDI_APP_WEB_FILES_HPP
