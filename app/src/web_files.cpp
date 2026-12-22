// SPDX-License-Identifier: BSD-3-Clause
#include "web_files.hpp"
#include "web_storage.hpp"
#include <limits>

#include "edi/io.hpp"
#include "edi/project_archive.hpp"
#include "online_fetch.hpp"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QScopeGuard>
#include <QStandardPaths>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#if defined(Q_OS_WASM)
#include <QtGui/private/qwasmlocalfileaccess_p.h>
#include <emscripten.h>

// The browser's folder upload (an `<input type="file" webkitdirectory>`, which every current browser offers):
// each chosen file is read and written into the page's memory under `root`, by its path relative to the chosen
// folder's parent, then edi_web_folder_copied(request, count) runs; a dismissed chooser calls
// edi_web_folder_cancelled(request). The input stays in the page, hidden, as `#edi-open-folder` until the choice
// ends, so a page driver can hand it a folder too.
EM_JS_DEPS(edi_web_files, "$FS,$stringToNewUTF8");

// A file of the site, read with a same-origin request that waits for its answer: a few megabytes at most, once per
// saved report. Its text in new memory the caller frees, or null.
EM_JS(char*, edi_web_site_file, (const char* path_utf8), {
    try {
        const request = new XMLHttpRequest();
        request.open("GET", UTF8ToString(path_utf8), false);
        request.overrideMimeType("text/plain; charset=utf-8");
        request.send(null);
        return request.status === 200 ? stringToNewUTF8(request.responseText) : 0;
    } catch (error) {
        return 0;
    }
});
EM_JS(void, edi_web_pick_folder, (int request, const char* root_utf8, double limit), {
    const root = UTF8ToString(root_utf8);
    document.getElementById("edi-open-folder")?.remove();
    const input = document.createElement("input");
    input.type = "file";
    input.id = "edi-open-folder";
    input.webkitdirectory = true;
    input.multiple = true;
    input.style.display = "none";
    input.addEventListener("cancel", () => {
        input.remove();
        Module._edi_web_folder_cancelled(request);
    });
    input.addEventListener("change", async () => {
        const files = Array.from(input.files);
        input.remove();
        // A file over the web app's bound refuses the folder before any file is read.
        const large = files.find((file) => file.size > limit);
        if (large) {
            Module._edi_web_folder_refused(request, stringToNewUTF8(large.name), large.size);
            return;
        }
        let copied = 0;
        let failed = false;
        for (const file of files) {
            const path = root + "/" + (file.webkitRelativePath || file.name);
            const dir = path.substring(0, path.lastIndexOf("/"));
            try {
                FS.mkdirTree(dir);
                FS.writeFile(path, new Uint8Array(await file.arrayBuffer()));
                copied += 1;
            } catch (e) {
                failed = true;
                console.error("edi: cannot copy " + path, e);
            }
        }
        Module._edi_web_folder_copied(request, failed ? -2 : copied);
    });
    document.body.appendChild(input);
    input.click();
});

namespace {
// The WebFiles instance whose folder requests the page's script answers.
QPointer<edi_app::WebFiles>& folder_owner() {
    static QPointer<edi_app::WebFiles> owner;
    return owner;
}
}  // namespace

extern "C" EMSCRIPTEN_KEEPALIVE void edi_web_folder_copied(int request, int count) {
    edi_app::WebFiles::folderCopied(request, count);
}
extern "C" EMSCRIPTEN_KEEPALIVE void edi_web_folder_cancelled(int request) {
    edi_app::WebFiles::folderCancelled(request);
}
extern "C" EMSCRIPTEN_KEEPALIVE void edi_web_folder_refused(int request, char* name_utf8, double bytes) {
    const QString name = QString::fromUtf8(name_utf8);
    std::free(name_utf8);
    edi_app::WebFiles::folderRefused(request, name, static_cast<qint64>(bytes));
}
#endif

namespace edi_app {

namespace {
// Holds a chosen file's bytes while the browser reads them in.
struct Incoming {
    QString name;
    QByteArray data;
};

#if defined(Q_OS_WASM)
// The largest data file the web app reads (edi ADR-0110; files from tools/probes/large_plain_data.py), the bound every
// browser read shares. Bigger files are refused before any byte is read.
constexpr qint64 web_data_file_bytes = static_cast<qint64>(web_read_bytes);

bool over_web_bound(qint64 bytes) { return web_data_file_bytes > 0 && bytes > web_data_file_bytes; }

QString too_large(const QString& name, qint64 bytes, bool in_folder) {
    const QString size = QString::number(static_cast<double>(bytes) / 1e6, 'f', 0);
    const QString limit = QString::number(static_cast<double>(web_data_file_bytes) / 1e6, 'f', 0);
    return in_folder ? WebFiles::tr("%1 in the chosen folder is %2 MB. The web app opens data files up to %3 MB; open "
                                    "it in the desktop app.").arg(name, size, limit)
                     : WebFiles::tr("This file is %1 MB. The web app opens data files up to %2 MB; open it in the "
                                    "desktop app.").arg(size, limit);
}
#endif

}  // namespace

bool WebFiles::available() {
#if defined(Q_OS_WASM)
    return true;
#else
    return false;
#endif
}

namespace {
QString memory_root() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).filePath(QStringLiteral("edi-web"));
}
}  // namespace

bool WebFiles::holds(const QString& path) {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath()).startsWith(QDir::cleanPath(memory_root()) + u'/');
}

// The folders uploads are written to, known while something holds them. Held and let go on the GUI thread and on the
// workers that read the files.
class WebUpload {
   public:
    explicit WebUpload(QString folder) : folder_(std::move(folder)) {}
    ~WebUpload();
    WebUpload(const WebUpload&) = delete;
    WebUpload& operator=(const WebUpload&) = delete;

   private:
    friend class WebFiles;
    struct Known {
        std::mutex guard;
        std::map<QString, std::weak_ptr<WebUpload>> uploads;  // by folder
        QString reported;  // the file a problem report names
        QString left;      // the folder of an upload let go, left with that file
    };
    static Known& known() {
        static auto* shared = new Known;  // never destroyed: a worker may let an upload go while the app ends
        return *shared;
    }
    const QString folder_;
};

namespace {
QString clean_path(const QString& path) { return QDir::cleanPath(QFileInfo(path).absoluteFilePath()); }
bool within(const QString& path, const QString& folder) { return path == folder || path.startsWith(folder + u'/'); }
}  // namespace

WebUpload::~WebUpload() {
    Known& all = known();
    const std::scoped_lock lock(all.guard);
    all.uploads.erase(folder_);
    if (!within(all.reported, folder_) || !QFileInfo(all.reported).isFile()) {
        QDir(folder_).removeRecursively();
        return;
    }
    all.left = folder_;
    QDirIterator files(folder_, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QString file = files.next();
        if (clean_path(file) != all.reported) QFile::remove(file);
    }
}

std::shared_ptr<WebUpload> WebFiles::adopt(const QString& directory) {
    const QString folder = clean_path(directory);
    WebUpload::Known& all = WebUpload::known();
    auto upload = std::make_shared<WebUpload>(folder);
    const std::scoped_lock lock(all.guard);
    all.uploads[folder] = upload;
    return upload;
}

WebUploads WebFiles::heldBy(const QList<QUrl>& files) {
    WebUploads held;
    WebUpload::Known& all = WebUpload::known();
    const std::scoped_lock lock(all.guard);
    if (all.uploads.empty()) return held;
    for (const QUrl& file : files) {
        const QString path = clean_path(file.toLocalFile());
        for (const auto& [folder, known] : all.uploads) {
            if (!within(path, folder)) continue;
            if (auto upload = known.lock(); upload && std::ranges::find(held, upload) == held.end())
                held.push_back(std::move(upload));
        }
    }
    return held;
}

void WebFiles::holdWhile(QObject* dialog, QObject* page, const QList<QUrl>& files) {
    if (dialog == nullptr || page == nullptr) return;
    auto held = std::make_shared<WebUploads>(heldBy(files));
    if (held->empty()) return;
    for (const QObject* holder : {dialog, page})
        connect(holder, &QObject::destroyed, holder, [held] { held->clear(); });
}

void WebFiles::keepReported(const QString& path) {
    if (path.isEmpty()) return;
    WebUpload::Known& all = WebUpload::known();
    const std::scoped_lock lock(all.guard);
    const QString file = clean_path(path);
    if (std::ranges::none_of(all.uploads, [&file](const auto& known) { return within(file, known.first); })) return;
    if (!all.left.isEmpty()) QDir(all.left).removeRecursively();
    all.left.clear();
    all.reported = file;
}

void WebFiles::deliverFiles(int request, std::shared_ptr<WebUpload> upload, const QList<QUrl>& files) {
    const auto held = std::move(upload);
    emit filesOpened(request, files);
}

void WebFiles::deliverFolder(int request, std::shared_ptr<WebUpload> upload, const QString& folder) {
    const auto held = std::move(upload);
    emit folderOpened(request, QUrl::fromLocalFile(folder));
}

QString WebFiles::freshDirectory(const QString& kind) {
    static int counter = 0;
    const QString root = memory_root();
    QString path;
    do {
        path = QDir(root).filePath(kind + QLatin1Char('-') + QString::number(++counter));
    } while (QFileInfo::exists(path));
    QDir().mkpath(path);
    return path;
}

// The archives are the core's (edi ADR-0052), the same bytes every surface writes and reads.
QByteArray WebFiles::pack(const QString& directory) {
    try {
        requireMembersBounded(directory);
        const std::string bytes = edi::project_archive_bytes(directory.toStdString());
        return QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size()));
    } catch (const std::exception&) {
        return {};
    }
}

void WebFiles::requireMembersBounded(const QString& directory) {
#if defined(Q_OS_WASM)
    // Every route that keeps a copy reads each member whole and gathers them, as an archive or as staged buffers,
    // before any is written: one member too large, or all of them together, is refused by the sizes on disk first.
    const QDir root(directory);
    const auto megabytes = [](qint64 bytes) { return QString::number(static_cast<double>(bytes) / 1e6, 'f', 0); };
    const QString limit = megabytes(web_data_file_bytes);
    qint64 total = 0;
    QDirIterator files(directory, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QString path = files.next();
        const QString member = root.relativeFilePath(path);
        if (edi::stored_member_excluded(member.toStdString())) continue;
        const qint64 bytes = QFileInfo(path).size();
        if (over_web_bound(bytes))
            throw edi::IoError(tr("%1 in this project is %2 MB. The web app saves files up to %3 MB; save the project "
                                  "in the desktop app.").arg(member, megabytes(bytes), limit).toStdString());
        total += bytes;
        if (over_web_bound(total))
            throw edi::IoError(tr("This project's files come to more than %1 MB. The web app saves projects up to %1 "
                                  "MB; save it in the desktop app.").arg(limit).toStdString());
    }
#else
    Q_UNUSED(directory);
#endif
}

QByteArray WebFiles::packAs(const QString& directory, const QString& name) {
    requireMembersBounded(directory);
#if defined(Q_OS_WASM)
    // The browser hands a download over whole, from memory: a project archive is held to the bound the web app's
    // own data files have, refused before it is read back rather than exhausting the page's memory.
    const auto bounded = [](qint64 bytes) {
        if (!over_web_bound(bytes)) return;
        const QString size = QString::number(static_cast<double>(bytes) / 1e6, 'f', 0);
        const QString limit = QString::number(static_cast<double>(web_data_file_bytes) / 1e6, 'f', 0);
        throw edi::IoError(tr("This project is %1 MB. The web app saves projects up to %2 MB; save it in the desktop "
                              "app.").arg(size, limit).toStdString());
    };
#else
    const auto bounded = [](qint64) {};
#endif
    if (name.endsWith(QStringLiteral(".h5"), Qt::CaseInsensitive)) {
        // HDF5 writes a file, so the project is written to a temporary one and read back.
        const std::string holder = edi::fresh_archive_directory("h5");
        const auto release = qScopeGuard([&holder] { edi::remove_archive_directory(holder); });
        const QString file = QDir(QString::fromStdString(holder)).filePath(QStringLiteral("project.h5"));
        edi::write_project_archive(directory.toStdString(), file.toStdString());
        QFile written(file);
        if (!written.open(QIODevice::ReadOnly)) throw edi::IoError("cannot read the written " + file.toStdString());
        bounded(written.size());
        return written.readAll();
    }
    const std::string bytes = edi::project_archive_bytes(directory.toStdString());
    bounded(static_cast<qint64>(bytes.size()));
    return QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size()));
}

QByteArray WebFiles::packFiles(const QList<QPair<QString, QByteArray>>& files) {
    std::vector<std::pair<std::string, std::string>> members;
    for (const auto& [path, data] : files) {
        members.emplace_back(path.toStdString(), data.toStdString());
    }
    try {
        const std::string bytes = edi::archive_bytes(members);
        return QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size()));
    } catch (const std::exception&) {
        return {};
    }
}

QString WebFiles::unpack(const QByteArray& archive, const QString& target, QString& error) {
    try {
        return QString::fromStdString(edi::unpack_project_archive(
            std::string_view(archive.constData(), static_cast<std::size_t>(archive.size())), target.toStdString()));
    } catch (const std::exception& refusal) {
        error = QString::fromUtf8(refusal.what());
        return {};
    }
}

QString WebFiles::projectIn(const QString& path, QString& error) {
    const QDir root(path);
    if (QFileInfo(root.filePath(QStringLiteral("project.edi"))).isFile()) {
        return root.absolutePath();
    }
    const QStringList folders = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (folders.size() == 1 && QFileInfo(root.filePath(folders.constFirst() + QStringLiteral("/project.edi"))).isFile()) {
        return root.absoluteFilePath(folders.constFirst());
    }
    error = QStringLiteral("the folder holds no project: no project.edi in it");
    return {};
}

int WebFiles::begin() {
    if (m_last == std::numeric_limits<int>::max()) return 0;
    const QPointer<WebFiles> self(this);
    const auto original_serial = m_last;
    if (m_active != 0) {
        const int superseded = m_active;
        m_active = 0;
        emit cancelled(superseded);
        if (!self || m_last != original_serial || m_active != 0) return 0;
    }
    m_active = ++m_last;
    return m_active;
}

bool WebFiles::finish(int request) {
    if (request == 0 || request != m_active) {
        return false;
    }
    m_active = 0;
    return true;
}

QUrl WebFiles::saveLocation(const QString& name) {
    QString folder = name.trimmed();
    folder.replace(QLatin1Char('/'), QLatin1Char('_')).replace(QLatin1Char('\\'), QLatin1Char('_'));
    if (folder.isEmpty() || folder == QStringLiteral(".") || folder == QStringLiteral("..")) {
        folder = QStringLiteral("project");
    }
    return QUrl::fromLocalFile(QDir(freshDirectory(QStringLiteral("save"))).filePath(folder));
}

int WebFiles::openProject() { return openFolder(false); }

int WebFiles::openDatasetFolder() { return openFolder(true); }

#if defined(Q_OS_WASM)

int WebFiles::openFolder(bool datasets) {
    const int request = begin();
    if (request == 0) return 0; // Receiver retirement/reentry admitted no request.
    const QString root = freshDirectory(QStringLiteral("open"));
    m_folders.insert(request, FolderRequest{root, adopt(root), datasets});
    folder_owner() = this;
    const double limit = web_data_file_bytes > 0 ? static_cast<double>(web_data_file_bytes)
                                                 : std::numeric_limits<double>::infinity();
    // The browser's chooser opens on the user's click, or on a click of its own once that has passed.
    WebStorage::instance()->onClick(
        tr("Choose the folder"),
        [request, where = root.toStdString(), limit] { edi_web_pick_folder(request, where.c_str(), limit); },
        [request] { folderCancelled(request); });
    return request;
}

void WebFiles::folderCopied(int request, int count) {
    const QPointer<WebFiles> owner = folder_owner();
    if (owner.isNull()) {
        return;
    }
    // Answered on the app's own turn, never inside the browser's event handler.
    QMetaObject::invokeMethod(
        owner.data(),
        [owner, request, count] {
            if (!owner.isNull()) {
                owner->answerFolder(request, count);
            }
        },
        Qt::QueuedConnection);
}

void WebFiles::folderCancelled(int request) { folderCopied(request, -1); }

void WebFiles::folderRefused(int request, const QString& name, qint64 bytes) {
    const QPointer<WebFiles> owner = folder_owner();
    if (owner.isNull()) return;
    QMetaObject::invokeMethod(
        owner.data(),
        [owner, request, name, bytes] {
            if (owner.isNull() || !owner->m_folders.contains(request)) return;
            owner->m_folders.remove(request);  // and what was copied
            if (owner->finish(request)) emit owner->failed(request, too_large(name, bytes, true));
        },
        Qt::QueuedConnection);
}

void WebFiles::answerFolder(int request, int count) {
    if (!m_folders.contains(request)) return;
    FolderRequest pending = m_folders.take(request);  // its copy goes with it, unless a receiver holds it
    const QString root = pending.root;
    if (!finish(request)) return;  // superseded: nobody waits for it
    if (count < 0) {
        if (count == -1) emit cancelled(request);
        else emit failed(request, QStringLiteral("Some files in the chosen folder could not be read"));
        return;
    }
    if (pending.datasets && count > 0) {
        const QDir upload(root);
        const QStringList folders = upload.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        const QString chosen = folders.size() == 1 && upload.entryList(QDir::Files).isEmpty()
                                   ? upload.filePath(folders.constFirst()) : root;
        deliverFolder(request, std::move(pending.upload), chosen);
        return;
    }
    QString error;
    const QString project = count > 0 ? projectIn(root, error) : QString();
    if (project.isEmpty()) {
        emit failed(request, QStringLiteral("cannot open the chosen folder: %1")
                                 .arg(count > 0 ? error : QStringLiteral("no file could be read")));
        return;
    }
    emit projectOpened(request, QUrl::fromLocalFile(project));
}

int WebFiles::openFiles(const QString& accept, bool multiple) {
    struct Batch {
        int expected = 0;
        bool refused = false;  // a file over the bound: the batch is answered and nothing more is read
        QString directory;
        std::shared_ptr<WebUpload> upload;
        std::vector<Incoming> files;
        QList<QUrl> written;
    };
    const int request = begin();
    if (request == 0) return 0; // Receiver retirement/reentry admitted no request.
    auto batch = std::make_shared<Batch>();
    batch->directory = freshDirectory(QStringLiteral("files"));
    batch->upload = adopt(batch->directory);
    // A batch that is not handed out (cancelled, refused, unwritable or superseded) reads no more bytes, and the copies
    // it already wrote go with their folder, as a refused folder's do.
    const auto retire = [](Batch& batch) {
        batch.refused = true;
        batch.files.clear();
        batch.upload.reset();
    };
    const QPointer<WebFiles> self(this);
    QString qtFilter = accept;
    qtFilter.replace(QLatin1Char(','), QLatin1Char(' '));
    // The browser's chooser opens on the user's click, or on a click of its own once that has passed.
    const std::string filter = qtFilter.toStdString();
    WebStorage::instance()->onClick(tr("Choose the files"), [self, request, batch, retire, filter, multiple] {
        QWasmLocalFileAccess::openFiles(
            filter,
            multiple ? QWasmLocalFileAccess::FileSelectMode::MultipleFiles
                     : QWasmLocalFileAccess::FileSelectMode::SingleFile,
            [self, request, batch, retire](int count) {
                batch->expected = count;
                if (count == 0) {
                    retire(*batch);
                    if (!self.isNull() && self->finish(request)) emit self->cancelled(request);
                }
            },
            [self, request, batch, retire](uint64_t size, const std::string& name) -> char* {
                // Asked before the browser reads a byte: a file over the bound, or of a request nobody waits for any
                // more, gets no buffer, so it is never read.
                if (batch->refused) return nullptr;
                if (self.isNull() || self->m_active != request) {
                    retire(*batch);
                    return nullptr;
                }
                if (over_web_bound(static_cast<qint64>(size))) {
                    retire(*batch);
                    if (self->finish(request))
                        emit self->failed(request,
                                          too_large(QString::fromStdString(name), static_cast<qint64>(size), false));
                    return nullptr;
                }
                batch->files.push_back(Incoming{QString::fromStdString(name), QByteArray()});
                batch->files.back().data.resize(static_cast<qsizetype>(size));
                return batch->files.back().data.data();
            },
            [self, request, batch, retire] {
                if (batch->refused) return;
                if (self.isNull() || self->m_active != request) {
                    retire(*batch);  // superseded, failed or cancelled: the rest of the batch is not kept
                    return;
                }
                Incoming& file = batch->files.back();
                const QString path = QDir(batch->directory).filePath(QFileInfo(file.name).fileName());
                // Closed before the file is handed on: an open QFile can still hold the end of its data in its buffer.
                QFile out(path);
                const bool kept =
                    out.open(QIODevice::WriteOnly) && out.write(file.data) == file.data.size() && out.flush();
                out.close();
                file.data = QByteArray();  // the copy in the page's file system is the one kept: held once, not twice
                if (!kept) {
                    const QString name = file.name;
                    retire(*batch);
                    self->finish(request);
                    emit self->failed(request, QStringLiteral("cannot keep %1 in memory").arg(name));
                    return;
                }
                batch->written.append(QUrl::fromLocalFile(path));
                if (batch->written.size() == batch->expected && self->finish(request)) {
                    self->deliverFiles(request, std::move(batch->upload), batch->written);
                }
            });
    }, [self, request, batch, retire] {
        retire(*batch);
        if (!self.isNull() && self->finish(request)) emit self->cancelled(request);
    });
    return request;
}

bool WebFiles::downloadProject(const QString& path) {
    const QString name = QDir(path).dirName() + QStringLiteral(".zip");
    QByteArray archive;
    try {
        if (QFileInfo(path).isDir()) archive = packAs(path, name);
    } catch (const std::exception& refusal) {
        emit failed(0, QString::fromUtf8(refusal.what()));
        return false;
    }
    if (archive.isEmpty()) {
        emit failed(0, QStringLiteral("cannot pack the project in %1").arg(path));
        return false;
    }
    return download(archive, name);
}

bool WebFiles::download(const QByteArray& data, const QString& name, std::function<void(bool handed)> handed,
                        std::function<bool()> wanted) {
    // The browser's save chooser opens on the user's click, or on a click of its own once that has passed, as after
    // a calculation or a capture.
    WebStorage::instance()->onClick(
        tr("Save %1").arg(name),
        [data, name, handed] {
            QWasmLocalFileAccess::saveFile(data, name.toStdString());
            if (handed) handed(true);
        },
        [handed] {
            if (handed) handed(false);
        },
        std::move(wanted));
    return true;
}

QByteArray WebFiles::siteFile(const QString& path) {
    char* text = edi_web_site_file(path.toUtf8().constData());
    if (text == nullptr) {
        return {};
    }
    QByteArray out(text);
    std::free(text);
    return out;
}

#else

int WebFiles::openFolder(bool /*datasets*/) {
    const int request = begin();
    if (request == 0) return 0; // Receiver retirement/reentry admitted no request.
    finish(request);
    emit failed(request, QStringLiteral("opening a project folder upload is the browser build's"));
    return request;
}

void WebFiles::folderCopied(int /*request*/, int /*count*/) {}

void WebFiles::folderCancelled(int /*request*/) {}

void WebFiles::folderRefused(int /*request*/, const QString& /*name*/, qint64 /*bytes*/) {}

void WebFiles::answerFolder(int /*request*/, int /*count*/) {}

int WebFiles::openFiles(const QString& /*accept*/, bool /*multiple*/) {
    const int request = begin();
    if (request == 0) return 0; // Receiver retirement/reentry admitted no request.
    finish(request);
    emit failed(request, QStringLiteral("opening files through the browser is the browser build's"));
    return request;
}

bool WebFiles::downloadProject(const QString& /*directory*/) {
    emit failed(0, QStringLiteral("downloading a project is the browser build's"));
    return false;
}

bool WebFiles::download(const QByteArray& /*data*/, const QString& /*name*/, std::function<void(bool)> /*handed*/,
                        std::function<bool()> /*wanted*/) {
    return false;
}

QByteArray WebFiles::siteFile(const QString& /*path*/) { return {}; }

#endif

}  // namespace edi_app
