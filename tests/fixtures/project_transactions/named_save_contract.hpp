// The end of a browser save of a named project: told once, with the outcome of its own write.
QJsonObject namedSave(const QString& source, const QString& mode) {
    // These outlive the session, whose end can still emit.
    QStringList ends;
    quint64 first = 0;
    quint64 second = 0;
    SavePolicyInput input(source, "linked");
    Session& session = input.session;
    openBrowserInput(session, input.input, "folder");
    session.project()->setIncludeDataOnSave("ask");
    PolicyQuestions questions(session);
    QObject::connect(&session, &Session::saveSettled, &session,
                     [&](quint64 id, const QString& state, const QString& why) {
                         const auto owner = id == first ? "first "
                                           : id == second && second != 0 ? "second "
                                                                         : "unexpected ";
                         ends.append(owner + state + (why.isEmpty() ? "" : " told"));
                     });
    const auto waits = [&](const char* step) {
        turn();
        need(ends.isEmpty() && session.saveOpen(first), step);
    };
    const auto pending = [&](const char* action) {
        for (std::size_t index = 0; index < jobs.size(); ++index)
            if (jobs[index].answer && jobs[index].action == action && !jobs[index].recovery) return int(index);
        return -1;
    };
    first = session.requestSave({}, {}, mode == "download");
    need(first > 0 && session.saveOpen(first), "The first browser save owns its request before it opens a question");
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
                second = session.requestSave({}, {}, true);
                need(second > 0 && second != first && session.saveOpen(second),
                     "The replacement download owns its own open save request");
                session.downloadWebProject({}, {}, false, second);
                questions.answer(questions.request(), "copy");
                finish(std::size_t(picker), true);
                need(pending("write") < 0, "A picker answered for a save that gave way writes nothing");
            } else {
                finish(std::size_t(picker), true);
                waits("The picked place alone does not end the save");
                const int write = pending("write");
                need(write >= 0, "The picked place is written");
                if (mode.startsWith("held-")) {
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
    need(second == 0 || !session.saveOpen(second), "The replacement request also ends under its own identity");
    need(std::none_of(ends.cbegin(), ends.cend(), [](const QString& end) { return end.startsWith("unexpected "); }),
         "Every reported save end belongs to one of the requests the test made");
    const bool unsaved = session.project()->modified();
    boundaryDownload = false;
    browser = false;
    QThreadPool::globalInstance()->waitForDone();  // The page texts still being written use this host's file boundary.
    return {{"mode", mode}, {"ends", QJsonArray::fromStringList(ends)}, {"modified", unsaved}};
}
