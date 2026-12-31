.pragma library

const fixedRoot = "tests/fixtures/projects/";
const cliRoot = "docs/user/cli/";
const appRoot = "app/examples/";

function fixed(relative) {
    return fixedRoot + relative;
}

function fixedUrl(relative) {
    return Qt.resolvedUrl(relative);
}

function liveCli(relative) {
    return cliRoot + relative;
}

function liveApp(relative) {
    return appRoot + relative;
}

function fixedArchivePath(relative) {
    return relative.startsWith(cliRoot) ? fixed(relative.slice(cliRoot.length)) : relative;
}
