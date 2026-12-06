// SPDX-License-Identifier: BSD-3-Clause

// The shared update policy (edi ADR-0106), injected into the controller and the app component.
function updateChannelSettings() {
    return installer.value("TargetDir") + "/update-channel.ini";
}

function savedUpdateChannel() {
    var contents = String(installer.readFile(updateChannelSettings(), "UTF-8"));
    var match = /(?:^|\n)channel=(stable|testing)(?:\r?\n|$)/.exec(contents);
    return match ? match[1] : "";
}

function legacyUpdateChannel() {
    var name = installer.value("TargetDir") + "/update-channel.txt";
    var channel = String(installer.readFile(name, "UTF-8")).trim();
    return channel === "testing" || channel === "stable" ? channel : "";
}

function writeUpdateChannel(channel) {
    // The Settings operation uses QSettings with atomic sync. Check the file because the operation
    // can report success when the sync failed (for example a protected folder).
    return installer.performOperation("Settings", [
        "path=" + updateChannelSettings(), "method=set", "key=channel", "value=" + channel
    ]) && savedUpdateChannel() === channel;
}
