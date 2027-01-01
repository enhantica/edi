// SPDX-License-Identifier: BSD-3-Clause

// The assistants are the installer's one choice, so they are checkboxes instead of the Framework's component tree: on
// the installation folder page of the installer, and on a page of its own when the maintenance tool adds or removes
// components. The tree page is hidden (Installer.qs) because macOS accessibility clients crashed the Framework's
// Qt on it (edi #150). This is ChatGPT's component; its form has a row for each assistant component (edi ADR-0108)
// and voice input for them last (edi ADR-0107).

// The rows, their sizes and the list, as the controller has them.
// @COMPONENT_LIST@

// Adds the form to the page unless an earlier run of this script in the same window has.
function addOnce(form, pageId, pageName) {
    var page = gui.pageWidgetByObjectName(pageName);
    if (page && gui.findChild(page, form))
        return;
    installer.addWizardPageItem(component, form, pageId);
}

var progressWatched = false;

function hideFrameworkProgress(pageId) {
    if (pageId !== QInstaller.PerformInstallation)
        return;
    var page = gui.pageWidgetByObjectName("PerformInstallationPage");
    if (!page || !gui.findChild(page, "EdiProgressBar"))
        return;
    ["ProgressBar", "ProgressLabel"].forEach(function (name) {
        var widget = gui.findChild(page, name);
        if (widget)
            widget.visible = false;
    });
}

// Change components: the sizes, here as well as in the controller, because an older release's tool runs this script with
// its own controller, which knows neither column. The controller's colour for the grey is not known here.
function fillChoices(form) {
    var parts = [];
    componentRows.forEach(function (row) {
        var entry = row.name === component.name ? component : installer.componentByName(row.name);
        if (entry || row.name === maintenanceComponent)
            parts.push(listPart(row, entry, false));
    });
    fillList(form, parts, "#888888");
}

function Component() {
    // The command line (install and remove by name, the protocol check) has no pages.
    if (installer.isCommandLineInstance())
        return;
    // The installing page's bar with its percentage beside it (Installer.qs feeds it), in every mode, and the last
    // page's box to open the program, in a row of its own (DoneForm.ui). Each once per window: "Make more changes"
    // restarts the tool in the same window and runs this script again, which added a second bar and box (owner,
    // 2026-12-02).
    addOnce("ProgressForm", QInstaller.PerformInstallation, "PerformInstallationPage");
    addOnce("DoneForm", QInstaller.InstallationFinished, "FinishedPage");
    // A restart keeps the controller the tool started with, which may be an older release's that sets up its pages
    // only once; so this newest script hides the Framework's own bar whenever our form is on the page.
    if (!progressWatched) {
        installer.currentPageChanged.connect(hideFrameworkProgress);
        progressWatched = true;
    }
    if (installer.isInstaller())
        installer.addWizardPageItem(component, "AssistantForm", QInstaller.TargetDirectory);
    // Changing components asks about them on a page of its own; updating takes everything installed and
    // goes straight to its summary (owner, 2026-11-26).
    else if (installer.isPackageManager())
        installer.addWizardPage(component, "AssistantForm", QInstaller.ReadyForInstallation);
    else
        return;
    // The Framework gives its added page a one-space subtitle, which draws a header band: cleared before it shows.
    var added = installer.isInstaller() ? null : gui.pageByObjectName("DynamicAssistantForm");
    if (added) {
        added.title = "";
        added.subTitle = "";
    }
    var form = component.userInterface("AssistantForm");
    if (!form)
        return;
    // The form's parts are in row widgets, so they are looked for by name at any depth.
    function part(name) { return gui.findChild(form, name); }
    // EasyDiffraction is always installed (ticked, fixed), each row with its size (Installer.qs).
    part("AppBox").visible = true;
    if (installer.isInstaller()) {
        // The folder field of our own (Installer.qs keeps the Framework's in step with it).
        part("FolderBox").visible = true;
    } else {
        // The licence and shortcut belong to installing, not to this choice; the space line stays (Installer.qs).
        ["LicenseBox", "ShortcutBox", "NoticeBox"].forEach(function (name) {
            part(name).visible = false;
        });
        fillChoices(added || form);
    }
    assistantChoices.forEach(function (choice) {
        var box = part(choice.row + "CheckBox");
        var carried = choice.name === component.name ? component : installer.componentByName(choice.name);
        part(choice.row + "Box").visible = !!carried;
        if (!carried || !box)
            return;
        if (installer.isInstaller()) {
            // The owner's choice of what starts ticked; the command line still installs only what it names.
            box.checked = choice.ticked;
            if (choice.ticked)
                installer.selectComponent(choice.name);
        } else {
            // Adding or removing components: each is ticked when installed.
            box.checked = carried.installed;
        }
        box.toggled.connect(function (checked) {
            if (checked)
                installer.selectComponent(choice.name);
            else
                installer.deselectComponent(choice.name);
        });
    });
}

// Captures (EDI_INSTALLER_CAPTURE) hold the progress page a few seconds when installing and when removing, so its
// picture and the accessibility check catch it: the marker installer is otherwise done at once and the Framework
// leaves the page by itself.
function holdProgress() {
    if (installer.environmentVariable("EDI_INSTALLER_CAPTURE") === "")
        return;
    var wait = systemInfo.kernelType === "winnt"
        // ping waits without reading input; PowerShell and timeout stall or refuse when it is redirected.
        ? [installer.environmentVariable("SystemRoot") + "\\System32\\cmd.exe", "/c", "ping -n 5 127.0.0.1 > nul"]
        : ["/bin/sleep", "4"];
    component.addOperation("Execute", wait.concat(["UNDOEXECUTE"], wait));
}

Component.prototype.createOperations = function () {
    component.createOperations();
    holdProgress();
};
