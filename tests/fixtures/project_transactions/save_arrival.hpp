// Another program writes into the project folder while Save runs on the desktop.
#include <functional>

namespace {
void arrivalWrite(const QString& path, const QByteArray& text) {
    need(QDir().mkpath(QFileInfo(path).path()), "The other program can make its folder");
    QFile file(path);
    need(file.open(QIODevice::WriteOnly) && file.write(text) == text.size(),
         "The other program writes its whole file");
}
QStringList arrivalNeighbours(const QString& folder) {
    return QDir(folder).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
}
QJsonObject saveArrival(const QString& source, const QStringList& spec) {
    need(spec.size() == 2, "The observation names what the other program does");
    const QString kind = spec[1];
    QTemporaryDir temp;
    const auto home = temp.filePath("home");
    need(QDir().mkpath(home), "The project has a folder around it");
    // Exercise the Mac's two spellings of a temporary directory on Linux too.
    const auto alias = temp.filePath("alias");
    std::filesystem::create_directory_symlink(home.toStdString(), alias.toStdString());
    const auto folder = copy(source, alias + "/project");
    const auto live = QFileInfo(folder).canonicalFilePath();
    need(!live.isEmpty() && live != folder,
         "The fixture and Save can name the same folder differently");
    const QDir project(folder);
    arrivalWrite(project.filePath("notes.txt"), "the user's first notes\n");
    arrivalWrite(project.filePath(".hidden-notes"), "the user's hidden notes\n");
    arrivalWrite(project.filePath("papers/plan.txt"), "the user's plan\n");
    arrivalWrite(project.filePath(".DS_Store"), "window places 1");

    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(folder)), "The project with the user's files opens");
    settle(session);
    const QString first = "described before the save";
    session.project()->setDescription(first);
    settle(session);

    const auto structures = QDir(project.filePath("structures")).entryList({"*.edi"}, QDir::Files);
    need(!structures.isEmpty(), "The project keeps a structure in a file of its own");
    const QMap<QString, QPair<QString, QByteArray>> writes{
        {"add", {"added.txt", "added by another program\n"}},
        {"add-hidden", {".added", "added by another program\n"}},
        {"add-nested", {"papers/added.txt", "added by another program\n"}},
        {"add-new-folder", {"figures/added.txt", "added by another program\n"}},
        {"change", {"notes.txt", "the user's longer second notes\n"}},
        {"change-same-size", {"notes.txt", "the user's other notes\n"}},
        {"change-hidden", {".hidden-notes", "the user's new hidden notes\n"}},
        {"change-nested", {"papers/plan.txt", "the user's new plan\n"}},
        {"add-dot-underscore-alone", {"._added.txt", "added by another program\n"}},
        {"add-with-system-file", {"added.txt", "added by another program\n"}},
        {"system-folder-settings", {"desktop.ini", "[.ShellClassInfo]\n"}},
        {"system-attributes-of-a-file", {"._notes.txt", "attributes of notes.txt"}},
        {"system-finder-new", {"papers/.DS_Store", "window places"}},
        {"system-finder-changed", {".DS_Store", "window places 2, longer"}},
        {"system-thumbnails", {"Thumbs.db", "small pictures"}},
        {"system-thumbnails-nested", {"papers/Thumbs.db", "small pictures"}}};
    const auto [name, text] = kind == "change-structure"
                                  ? QPair<QString, QByteArray>{"structures/" + structures.front(), {}}
                                  : writes.value(kind);
    need(!name.isEmpty() || kind == "sync-time" || kind == "none", "The observation knows this kind of write");

    bool arrived = false;
    QMap<QString, QByteArray> then;
    beforeSaveMove = [&](const QString& from, const QString& to) {
        const QFileInfo previous(to);
        if (arrived || previous.fileName() != "previous" || QFileInfo(from).canonicalFilePath() != live)
            return;
        // The real swap moves the earlier project aside only after the stage is complete.
        QFile record(previous.dir().filePath("staged/project.edi"));
        need(!previous.exists() && record.open(QIODevice::ReadOnly) &&
                 record.readAll().contains(first.toUtf8()),
             "The edited staged project exists before Save moves the original folder aside");
        if (kind == "sync-time") {
            for (const QString path : {"notes.txt", "papers/plan.txt"}) {
                QFile file(project.filePath(path));
                need(file.open(QIODevice::ReadWrite) &&
                         file.setFileTime(QDateTime::currentDateTime().addSecs(3600), QFileDevice::FileModificationTime),
                     "The sync client sets a new time and leaves the content");
            }
        } else if (kind == "change-structure") {
            QFile file(project.filePath(name));
            need(file.open(QIODevice::Append) && file.write("\n# a remark typed in an editor\n") > 0,
                 "The user's editor saves the structure's file");
        } else if (kind != "none") {
            if (kind == "add-with-system-file") arrivalWrite(project.filePath("papers/.DS_Store"), "window places");
            arrivalWrite(project.filePath(name), text);
        }
        then = image(folder, true);
        arrived = true;
    };
    const auto clear = qScopeGuard([] { beforeSaveMove = nullptr; });
    const auto around = arrivalNeighbours(home);
    QSignalSpy questions(&session, &Session::saveOverwriteNeeded);
    const auto save = [&](QString& message) {
        QSignalSpy settled(&session, &Session::deferredSaveSettled);
        bool saved = session.save();
        if (!saved && session.saveGoesOn()) {
            pumpUntil([&] { return !session.saveGoesOn() || !questions.isEmpty(); },
                      "The save comes to its end or asks the user");
            saved = !settled.isEmpty() && settled.last().at(0).toBool();
        }
        turn();
        message = saved ? QString() : session.lastError();
        return saved;
    };
    const auto described = [&](const QString& words) {
        QFile file(project.filePath("project.edi"));
        return file.open(QIODevice::ReadOnly) && file.readAll().contains(words.toUtf8());
    };
    QString message, secondMessage;
    const bool saved = save(message);
    const auto after = image(folder, true);
    const auto left = arrivalNeighbours(home);
    const bool firstDescribed = described(first);
    beforeSaveMove = nullptr;
    const QString second = "described after the save";
    session.project()->setDescription(second);
    settle(session);
    const bool secondSaved = save(secondMessage);
    const auto last = image(folder, true);
    const auto held = then.value(name);
    return {{"arrived", arrived},
            {"file", QFileInfo(name).fileName()},
            {"saved", saved},
            {"message", message},
            {"folderAsItWas", after == then},
            {"fileKept", name.isEmpty() || after.value(name) == held},
            {"described", firstDescribed},
            {"notesKept", after.value("notes.txt") == then.value("notes.txt") &&
                              after.value("papers/plan.txt") == then.value("papers/plan.txt") &&
                              after.value(".hidden-notes") == then.value(".hidden-notes")},
            {"nothingLeftBeside", left == around && arrivalNeighbours(home) == around},
            {"secondSaved", secondSaved},
            {"secondMessage", secondMessage},
            {"secondQuestion", questions.isEmpty() ? QString() : questions.last().at(1).toString()},
            {"secondDescribed", described(second)},
            {"secondFileKept", name.isEmpty() || last.value(name) == held}};
}
}  // namespace
