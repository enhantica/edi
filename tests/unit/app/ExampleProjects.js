.pragma library
.import ReportAcceptance 1.0 as Acceptance
.import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots

function bundled(test, session, id) {
    const model = session.examples;
    const search = model.searchText, filter = model.filterValue;
    model.searchText = "";
    model.filterValue = "";
    let present = false;
    for (let row = 0; row < model.count; ++row)
        present = present || model.text(row, "exampleId") === id;
    model.searchText = search;
    model.filterValue = filter;
    test.verify(present, "Example precondition: the requested id is bundled: " + id);
    return present && session.openExample(id);
}

function openPublished(test, session, id) {
    return bundled(test, session, id);
}

function waitForOpen(test, session, id) {
    test.tryCompare(session, "openingExample", false, 10000, "ADR-0068: the accepted example request finishes before its project is used: " + id);
    test.verify(session.project !== null && session.openedExample === id, "ADR-0068: completion opens the requested example, with a non-null project rather than a stale or refused request: " + id + "; actual " + session.openedExample + "; error " + session.lastError);
}

function fixtureSource(id) {
    if (!/^[a-z0-9]+(?:[-_][a-z0-9]+)+$/.test(id))
        throw new Error("Invalid example project ID: " + id);
    const root = Qt.resolvedUrl("../../../");
    const manifest = JSON.parse(Acceptance.SettingsProof.text(root, ExampleRoots.fixed("manifest.json")));
    if (!Object.prototype.hasOwnProperty.call(manifest.projects, id))
        throw new Error("Unknown fixed example or CLI fixture: " + id);
    const directory = manifest.projects[id].directory + "/project";
    const relative = ExampleRoots.fixed(directory);
    if (!Acceptance.SettingsProof.fileObservation(root, relative + "/project.edi").exists)
        throw new Error("Missing example project: " + id);
    return ExampleRoots.fixedUrl(directory);
}

function fixture(session, id) {
    return session.openProject(Acceptance.SettingsProof.copyProject(fixtureSource(id)));
}

function open(session, id) {
    return fixture(session, id);
}
