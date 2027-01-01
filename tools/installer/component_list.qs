// SPDX-License-Identifier: BSD-3-Clause

// The component lists of the installer, the updater and Change components (edi ADR-0071), one source for all of them:
// package.py puts it into the controller (Installer.qs) and into the assistant component's script
// (assistantscript.qs), because an older release's tool keeps its own controller and runs the newer script and form.
var appComponent = "org.easydiffraction.app";
// The maintenance tool is a hidden (virtual) component, installed and updated with the rest. The pages show it as a
// row of its own, ticked and fixed as EasyDiffraction, between it and the assistants (owner, 2026-11-26).
var maintenanceComponent = "org.easydiffraction.app.maintenancetool";
// Every component row, in the pages' order (AssistantForm.ui). EasyDiffraction and the tool are ticked and fixed; the
// others are choices: ChatGPT, Claude and GitHub Copilot (edi ADR-0108), then voice input for them (edi ADR-0107).
// `ticked` is how a choice starts when installing. A component the installer does not carry has no row.
var componentRows = [{name: appComponent, row: "App", fixed: true},
                     {name: maintenanceComponent, row: "Maintenance", fixed: true},
                     {name: "org.easydiffraction.app.assistant", row: "Assistant", ticked: true},
                     {name: "org.easydiffraction.app.claude", row: "Claude", ticked: false},
                     {name: "org.easydiffraction.app.copilot", row: "Copilot", ticked: false},
                     {name: "org.easydiffraction.app.voice", row: "Voice", ticked: false}];
var assistantChoices = componentRows.filter(function (row) { return !row.fixed; });
// The size of the Framework's binary (package.py), which an installation writes as its tool where no package holds
// the tool: on Linux, whose tool component carries only the tool's Qt runtime (edi ADR-0109), and where there is no
// tool component at all.
var toolBytes = Number("@TOOL_BYTES@") || 0;

// The rows stand 32 apart: 24 high (AssistantForm.ui) with 8 between them. A size column is 97 wide with 8 before it.
var LIST_ROW = 24;
var LIST_GAP = 8;
var LIST_COLUMN = 97 + 8;
var LIST_EDGE = 6;
// The gap above the heads: a group gap (24) to their text, which stands in the middle of a row 24 high.
var LIST_ABOVE = 20;
var LIST_BOX = 16;
// A size nobody knows, or a part that is written without being downloaded.
var NO_SIZE = "\u2013";

// One decimal ("87.9 MB", "1.1 GB"), none for bytes.
function sizeText(bytes) {
    if (!(bytes > 0))
        return NO_SIZE;
    var units = ["B", "KB", "MB", "GB"];
    var value = Number(bytes);
    var unit = 0;
    while (Number(value.toFixed(unit === 0 ? 0 : 1)) >= 1000 && unit < units.length - 1) {
        value /= 1000;
        unit += 1;
    }
    return value.toFixed(unit === 0 ? 0 : 1) + " " + units[unit];
}

// What an installed component takes, from the installation's own record. The Framework's UncompressedSize is the
// repository's for a component that is also there, so that of a newer version while an older one is installed.
function installedBytes(name) {
    var record = String(installer.readFile(installer.value("TargetDir") + "/components.xml", "UTF-8"));
    var bytes = NaN;
    record.split("<Package>").forEach(function (entry) {
        var size = /<Size>(\d+)<\/Size>/.exec(entry);
        if (size && entry.indexOf("<Name>" + name + "</Name>") >= 0)
            bytes = Number(size[1]) || NaN;
    });
    return bytes;
}

// One row's sizes in bytes, NaN where unknown. `component` is null only for the tool where no component holds it. A part
// is `there` when it is installed and stays as it is; `updated` says that its new version comes. Only a component of an
// online repository is downloaded: CompressedSize is its packed size, UncompressedSize what it takes unpacked. A download
// of 0 is a part the installer writes from itself.
function listPart(row, component, updated) {
    var there = !updated && (component ? component.installed : !installer.isInstaller());
    var disk = there ? installedBytes(row.name) : NaN;
    if (isNaN(disk) && component)
        disk = Number(component.value("UncompressedSize")) || NaN;
    if (row.name === maintenanceComponent && (isNaN(disk) || systemInfo.kernelType === "linux"))
        disk = (disk || 0) + toolBytes || NaN;
    var online = component !== null && component.fromOnlineRepository;
    return {row: row.row, name: component ? listName(component) : "Maintenance Tool", there: there, disk: disk,
            online: online, download: there || !online ? 0 : Number(component.value("CompressedSize")) || NaN, change: 0};
}

function listName(component) {
    return component.name === maintenanceComponent ? "Maintenance Tool" : component.value("DisplayName");
}

// The offline installer carries every part, so its list has no Download column.
function listDownloads(parts) {
    return !installer.isInstaller() || parts.some(function (part) { return part.online; });
}

// The line under the heading: what the parts being added (change 1) download and take, what those being removed (-1)
// free, and what the disk has left where it is given. A sum with an unknown size in it is left out.
function listSums(parts, available) {
    function sum(change, field) {
        return parts.reduce(function (bytes, part) { return part.change === change ? bytes + part[field] : bytes; }, 0);
    }
    var said = [[sum(1, "download"), " to download"], [sum(1, "disk"), " on disk"], [sum(-1, "disk"), " freed"]]
        .filter(function (each) { return each[0] > 0; })
        .map(function (each) { return sizeText(each[0]) + each[1]; }).join(", ");
    return said + (said !== "" && available > 0 ? " (" + sizeText(available) + " available)" : "");
}

function listDownload(part) {
    return part.there ? "installed" : sizeText(part.download);
}

// Fills the form's rows (AssistantForm.ui); `minor` is the colour of the heads and of "installed".
function fillList(page, parts, minor) {
    var downloads = listDownloads(parts);
    function put(name, text, grey) {
        var label = gui.findChild(page, name);
        if (!label)
            return;
        var style = grey ? "color: " + minor : "";
        if (String(label.styleSheet) !== style)
            label.styleSheet = style;
        if (text !== null && String(label.text) !== text)
            label.text = text;
        if (/Download/.test(name))
            label.visible = downloads;
    }
    put("DownloadHead", null, true);
    put("DiskHead", null, true);
    parts.forEach(function (part) {
        put(part.row + "DownloadLabel", listDownload(part), part.there);
        put(part.row + "DiskLabel", sizeText(part.disk), false);
    });
}

// The same list as text, for the summary pages, whose page can hold no form: the same rows, columns and boxes, ticked
// but for what is removed and drawn disabled. An invisible image as high as the row stands in the last column, so a
// row's height does not follow the font. A name too long for its column breaks; a size never does.
function listTable(parts, minor, dark) {
    var downloads = listDownloads(parts);
    function row(above, height, below, box, name, download, disk, there) {
        var pad = "padding: " + above + "px 0 " + below + "px 0; ";
        // A text line stands a pixel above the middle of an image beside it, so the texts begin a pixel lower.
        var low = "padding: " + (above + 1) + "px 0 " + (below - 1) + "px 0; ";
        function size(text, grey) {
            return '<td width="' + LIST_COLUMN + '" align="right" valign="middle" style="' + low
                + (grey ? "color: " + minor : "") + '">' + text.replace(" ", "&nbsp;") + "</td>";
        }
        return '<tr><td width="' + (LIST_EDGE + LIST_BOX + 7) + '" valign="middle" style="' + pad + "padding-left: "
            + LIST_EDGE + 'px; font-size: 1px">' + box + '</td><td valign="middle" style="' + low + '">' + name + "</td>"
            + (downloads ? size(download, box === "" || there) : "") + size(disk, box === "")
            + '<td width="' + LIST_EDGE + '" style="' + pad + 'font-size: 1px"><img style="vertical-align: top"'
            + ' src=":/metadata/edi/strut.png" width="1" height="' + height + '"></td></tr>';
    }
    var half = LIST_GAP / 2;
    return '<table width="100%" cellspacing="0" cellpadding="0">'
        + row(LIST_ABOVE, LIST_ROW, half, "", "", "Download", "On disk", false)
        + parts.map(function (part) {
            var image = (part.change < 0 ? "unchecked-disabled" : "checked-disabled") + (dark ? "-dark" : "");
            return row(half, LIST_ROW, half, '<img style="vertical-align: top" src=":/metadata/edi/' + image + '.png" width="'
                + LIST_BOX + '" height="' + LIST_BOX + '">', part.name, listDownload(part), sizeText(part.disk), part.there);
        }).join("") + "</table>";
}
