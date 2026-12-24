// SPDX-License-Identifier: BSD-3-Clause
.pragma library
.import QtQuick.Controls 2.15 as Controls

function confirm(test, app, options = {}) {
    const dialog = test.findChild(app, "dataLoad.options");
    test.verify(dialog !== null, "ADR-0126: the window owns the measured-data question");
    test.tryVerify(() => {
        test.settle?.();
        return dialog.opened;
    }, 10000, "ADR-0126: the measured file reaches the rendered question");
    test.verify(test.waitForPolish(dialog.contentItem), "The measured-data question completes layout before input");
    const optionsToUncheck = options.uncheck ?? [];
    if (optionsToUncheck.length > 0) {
        app.update();
        test.verify(test.waitForRendering(dialog.contentItem),
                    "The measured-data question renders its laid-out options before pointer input");
    }
    for (const name of optionsToUncheck) {
        const box = test.findChild(dialog.contentItem, "dataLoad." + name);
        test.verify(box !== null && box.visible && box.enabled && box.checked,
                    "The automatic option starts checked and enabled before the test declines it: " + name);
        const point = box.indicator.mapToItem(box, box.indicator.width / 2, box.indicator.height / 2);
        test.mouseClick(box, point.x, point.y);
        test.compare(box.checked, false, "The rendered option is declined: " + name);
    }
    const ok = dialog.standardButton(Controls.Dialog.Ok);
    test.verify(ok !== null && ok.visible, "ADR-0126: the measured-data question offers an OK action");
    test.tryCompare(ok, "enabled", true, 3000, "ADR-0126: the answered essentials permit publication");
    test.mouseClick(ok, ok.width / 2, ok.height / 2);
}

function answerOneWay(test, question, accept) {
    test.verify(question !== null && question !== undefined,
                "ADR-0149: the production window owns the one-way question");
    test.tryVerify(() => question.opened, 5000,
                   "ADR-0149: the one-way question is shown before it is answered");
    test.verify(test.waitForPolish(question.contentItem),
                "The one-way question lays out its visible actions");
    const button = question.standardButton(accept ? Controls.Dialog.Ok : Controls.Dialog.Cancel);
    test.verify(button?.visible && button.enabled, "The one-way question offers the requested action");
    test.mouseClick(button, button.width / 2, button.height / 2);
}

function removeExperiments(test, app, project) {
    // One question for each experiment with measured data; each must go before the next is asked about.
    for (let left = project.experiments.count; left > 0; --left) {
        project.removeExperiment(0);
        if (project.experiments.count === left) {
            const asked = () => test.findChild(app, "experiments.removeData");
            test.tryVerify(() => asked() !== null, 5000,
                           "ADR-0149: removing an experiment with measured data asks first");
            answerOneWay(test, asked(), true);
            test.tryVerify(() => asked() === null, 5000, "The answered question closes before the next removal");
        }
        test.tryCompare(project.experiments, "count", left - 1, 5000,
                        "The agreed removal takes exactly one experiment out of the project");
    }
}

function confirmModel(test, project) {
    test.tryVerify(() => project.dataLoadQuestion.active, 10000,
                   "ADR-0126: the model-only test reaches the measured-data question");
    test.verify(project.applyDataLoadDefaults(), "ADR-0126: the model-only test confirms the load");
}

function run(test, app, project, start, options = {}) {
    const previous = project.startedDataLoad();
    const settlements = [];
    const record = (id, loaded) => settlements.push([id, loaded]);
    project.dataLoadSettled.connect(record);
    try {
        start();
        test.tryVerify(() => project.startedDataLoad() > 0 && project.startedDataLoad() !== previous,
                       10000, "ADR-0110: the measured-data action starts a new numbered load");
        const load = project.startedDataLoad();
        if (app)
            confirm(test, app, options);
        else
            confirmModel(test, project);
        test.tryVerify(() => settlements.length > 0, options.settling ?? 15000,
                       "ADR-0110: the measured-data load reaches its terminal outcome");
        test.compare(settlements, [[load, true]],
                     "ADR-0110: the requested measured data is published successfully: " + project.lastError);
    } finally {
        project.dataLoadSettled.disconnect(record);
    }
}
