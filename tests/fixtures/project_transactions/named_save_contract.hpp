// The end of a browser save of a named project: told once, with the outcome of its own write.
QJsonObject namedSave(const QString& source, const QString& mode) {
    // These outlive the session, whose end can still emit.
    QStringList ends;
    quint64 first = 0;
    SavePolicyInput input(source, "linked");
    Session& session = input.session;
    openBrowserInput(session, input.input, "folder");
    session.project()->setIncludeDataOnSave("ask");
    session.project()->setTitle("Edited since it was opened");
    PolicyQuestions questions(session);
    QObject::connect(&session, &Session::saveSettled, &session,
                     [&](quint64 id, const QString& state, const QString& why) {
                         ends.append((id == first ? "first " : id == first + 1 ? "second " : "unexpected ") + state + (why.isEmpty() ? "" : " told"));
                     });
    QStringList waited;  // what the page that asked for the save was told
    QJSEngine scripts;
    const QJSValue told = scripts.newArray();
    const QJSValue tell = scripts.evaluate("(function(ends) { return state => ends.push(state); })").call({told});
    const auto waits = [&](const char* step) {
        turn();
        need(ends.isEmpty() && session.saveOpen(first) && told.property("length").toInt() == 0, step);
    };
    const auto pending = [&](const char* action) {
        for (std::size_t index = 0; index < jobs.size(); ++index)
            if (jobs[index].answer && jobs[index].action == action && !jobs[index].recovery) return int(index);
        return -1;
    };
    first = session.requestSave("", tell);
    need(first > 0, "The request is open before the browser is asked");
    if (mode == "download")
        session.downloadWebProject({}, {}, false, first);
    else
        session.saveWebProjectAs("folder", false, {}, first);
    waits("A save that asks about its data has not ended");
    need(questions.count() == 1, "The browser save asks about linked data");
    boundaryDownload = true;
    if (mode == "question-cancelled") {
        questions.answer(questions.request(), "cancel");
    } else {
        questions.answer(questions.request(), "copy");
        if (mode != "download") {
            waits("The answer alone does not end the save: the browser still asks for the place");
            const int picker = pending("pickSave");
            need(picker >= 0, "The answered save reaches the browser's picker");
            if (mode == "picker-cancelled") {
                auto answer = std::move(jobs[std::size_t(picker)].answer);
                jobs[std::size_t(picker)].answer = {};
                WebStorageAnswer cancelled;
                cancelled.cancelled = true;
                answer(cancelled);
            } else if (mode == "picker-opened") {
                // Another project opens while the browser still asks for the place: nothing is written for the first.
                const auto next = copy(source, input.temp.filePath("successor"));
                browser = false;
                const bool opened = session.openProject(QUrl::fromLocalFile(next));
                need(opened, qPrintable("Another project opens before the write: " + session.lastError()));
                browser = true;
                settle(session);
                finish(std::size_t(picker), true);
                need(pending("write") < 0, "A picker answered for a replaced project writes nothing");
            } else if (mode == "picker-late") {
                // Another save takes its place; the old picker's answer then writes nothing.
                session.downloadWebProject();
                questions.answer(questions.request(), "copy");
                finish(std::size_t(picker), true);
                need(pending("write") < 0, "A picker answered for a save that gave way writes nothing");
            } else {
                finish(std::size_t(picker), true);
                waits("The picked place alone does not end the save");
                const int write = pending("write");
                need(write >= 0, "The picked place is written");
                if (mode == "held-again") {
                    // A second request while the browser writes is refused, and the first keeps what waits for it.
                    need(session.requestSave("close", tell) == 0 && session.lastError().contains("still being saved"),
                         "A write under way refuses another save in plain words");
                    waits("The refused request leaves the first one waiting");
                } else if (mode.startsWith("held-")) {
                    const auto next = copy(source, input.temp.filePath("successor"));
                    browser = false;
                    const bool opened = session.openProject(QUrl::fromLocalFile(next));
                    browser = true;
                    need(!opened && session.lastError().contains("being saved"),
                         "No other project opens while the browser writes this one");
                    waits("A write under way has not ended");
                }
                finish(std::size_t(write), !mode.endsWith("refused"));
            }
        }
    }
    for (int pass = 0; pass < 8; ++pass) turn();
    need(!session.saveOpen(first), "An ended save is no longer open");
    const bool unsaved = session.project()->modified();
    boundaryDownload = false;
    browser = false;
    QThreadPool::globalInstance()->waitForDone();  // The page texts still being written use this host's file boundary.
    waited = told.toVariant().toStringList();
    // The end each way has, written down here: nothing of it is read from the app.
    const QMap<QString, QStringList> expected{
        {"written", {"first saved"}}, {"write-refused", {"first refused"}}, {"question-cancelled", {"first rejected"}},
        {"picker-cancelled", {"first rejected"}}, {"picker-opened", {"first superseded"}},
        {"picker-late", {"first superseded", "second saved"}}, {"held-written", {"first saved"}},
        {"held-refused", {"first refused"}}, {"held-again", {"first saved"}}, {"download", {"first saved"}}};
    need(expected.contains(mode), "The way is one of those written down");
    need(ends == expected.value(mode), qPrintable("Each save ends once: " + ends.join(", ")));
    need(waited == QStringList{ends.constFirst().section(' ', 1, 1)}, qPrintable("What waits is told once: " + waited.join(", ")));
    need(unsaved == !QStringList{"written", "held-written", "held-again", "picker-opened"}.contains(mode),
         "Only a project written to its place, or one just opened, has no unsaved changes");
    return {{"mode", mode}, {"ends", QJsonArray::fromStringList(ends)}, {"modified", unsaved}};
}
