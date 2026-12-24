"""Save pressed with a title still in its field while the user watches a fit in the app."""

from tests.system.app import test_shown_fit_history as past
from tests.system.app import test_visible_staged_fit as shown
from tests.system.py import test_e11_t5_dev_native_integration as native

TITLE = 'Typed while the fit was shown'
TITLE_SHOWN = "testAppObjects.snapshot().some(o => o.objectName === 'project.title' && o.visible)"
FIT_ENDED = "Session.project.undoBlocked === '' && !saveError.visible"
# The first box the fit ticks finds the user on the Project page with a new title in its field.
# `saveProject` is what the Save shortcut and the Save button call.
TYPE_AND_SAVE = """
    const scale = Array.from({length: table.count}, (_, i) => table.item(i, 'parameter'))
                       .find(p => p.path === SCALE_PATH);
    scale.freeChanged.connect(() => Qt.callLater(() => {
        if (!scale.free || watch.log.typed || project.fit.running)
            return;
        AppState.open(AppState.Page.Project);
        const field = named('project.title');
        field.forceActiveFocus();
        field.clear();
        field.insert(0, TYPED_TITLE);
        const typed = {focus: field.activeFocus, text: field.text, title: project.title,
                       playing: project.undoBlocked !== ''};
        window.saveProject();
        typed.kept = project.title;
        watch.log.typed = typed;
    }));
""".replace('SCALE_PATH', repr(shown.SCALE)).replace('TYPED_TITLE', repr(TITLE))


def written(project):
    """The files that hold the values, Free flags and relations a fit changes."""
    folders = ('structures', 'experiments', 'analysis')
    return {
        path.relative_to(project).as_posix(): path.read_bytes()
        for folder in folders
        for path in sorted((project / folder).rglob('*.edi'))
    }


def title_saved(project):
    return TITLE in (project / 'project.edi').read_text(encoding='utf-8')


def test_save_takes_the_typed_title_and_none_of_the_shown_fit(tmp_path):
    # ADR-0149, point 9: text still being typed ends nothing. A title the project has taken ends
    # the fit and stays, the fit takes back what it wrote, and no save holds a step of it.
    project = shown.fitted_project(tmp_path)
    with shown.shown_fit(tmp_path, project, [shown.SCALE, shown.BACKGROUND]) as actor:
        titles = past.seed_history(actor, 1, modified=False)
        assert native.qml(
            actor, '(() => { AppState.open(AppState.Page.Project); return true; })()'
        ), 'The user can open the Project page'
        actor.until(lambda _row: native.qml(actor, TITLE_SHOWN))
        observer = shown.WATCH.replace('return true;', f'{TYPE_AND_SAVE}\nreturn true;')
        assert native.qml(actor, observer), 'Follow the shown fit up to the first box it ticks'
        before, files = past.science(actor), written(project)

        shown.submit(actor)
        shown.await_playback(actor, shown.stop_has_settled)
        # A save asked for before the fit has ended may be refused with a message: closed here.
        assert native.qml(actor, '(() => { saveError.close(); return true; })()'), (
            'The user can close the message of a refused save'
        )
        shown.await_playback(actor, lambda host: native.qml(host, FIT_ENDED))
        typed = native.qml(actor, shown.LOG).get('typed')
        assert typed, 'The title must be typed after the fit ticked its first box'
        assert typed['focus'] and typed['text'] == TITLE, 'The user types in the Title field'
        assert typed['playing'] and typed['title'] == titles[-1], (
            'Text still being typed neither ends the fit nor changes the project'
        )
        assert typed['kept'] == TITLE, 'Save takes the typed title into the project'

        after = past.history(actor)
        assert after['title'] == TITLE, 'The title stays once it has ended the fit'
        assert past.science(actor) == before, 'The ended fit takes back everything it changed'
        assert written(project) == files, 'No file may hold a step of the shown fit'
        assert after['modified'] is not title_saved(project), (
            'The project counts as saved only when its file holds the title'
        )

        assert actor.command('save')['reply']['saved'], 'The project can be saved after the fit'
        assert title_saved(project), 'The saved project holds the typed title'
        assert written(project) == files, 'That save holds the title and no step of the fit'
        past.step(actor, 'undo')
        assert past.history(actor)['title'] == titles[-1], 'One Undo takes back the title alone'
        assert past.science(actor) == before, 'That Undo leaves the values and flags as they were'
