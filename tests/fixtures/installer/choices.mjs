// SPDX-License-Identifier: BSD-3-Clause
// Exercise the shipped IFW script callbacks against an observable wizard port.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {createContext, runInContext} from 'node:vm';

const root = process.argv[2];
const carriesClaude = process.argv.includes('--with-claude');
const carriesMaintenance = process.argv.includes('--with-maintenance');
const descriptionsFlag = process.argv.indexOf('--check-descriptions');
const maintenanceForm = descriptionsFlag === -1 ? null : JSON.parse(process.argv[descriptionsFlag + 1]);
const offline = process.argv.includes('--offline');
const unknownVoice = process.argv.includes('--unknown-voice');
const source = name => readFileSync(join(root, name), 'utf8');
// The controller and the assistant component's script as package.py writes them.
const scripts = JSON.parse(readFileSync(0, 'utf8'));
const ui = source('AssistantForm.ui');
for (const name of ['AssistantCheckBox', 'ClaudeCheckBox', 'CopilotCheckBox', 'VoiceCheckBox', 'LicenseCheckBox'])
  assert.match(ui, new RegExp('<widget class="QCheckBox" name="' + name + '"'),
    'Every install choice is an actual checkbox widget');
assert.doesNotMatch(ui, /<widget class="QTree(?:View|Widget)"/,
  'The embedded choices contain no replacement component tree');

for (const head of ['DownloadHead', 'DiskHead'])
  assert.match(ui, new RegExp('name="' + head + '"(?:(?!</widget>)[^])*<string>'
    + (head === 'DiskHead' ? 'On disk' : 'Download') + '</string>'), 'The form heads its two size columns');
for (const label of ['DownloadHead', 'DiskHead', ...['App', 'Maintenance', 'Assistant', 'Claude', 'Copilot', 'Voice']
  .flatMap(row => [row + 'DownloadLabel', row + 'DiskLabel'])])
  assert.match(ui, new RegExp('<widget class="QLabel" name="' + label + '">(?:(?!</widget>)[^])*Qt::AlignRight'),
    'Every size and its head stand at the right of their column: ' + label);

function signal() {
  const handlers = new Set();
  return {
    connect: handler => handlers.add(handler),
    disconnect: handler => handlers.delete(handler),
    emit(...args) { for (const handler of [...handlers]) handler(...args); },
  };
}

const assistantName = 'org.easydiffraction.app.assistant';
const claudeName = 'org.easydiffraction.app.claude';
const copilotName = 'org.easydiffraction.app.copilot';
const voiceName = 'org.easydiffraction.app.voice';
const appName = 'org.easydiffraction.app';
const maintenanceName = 'org.easydiffraction.app.maintenancetool';
const selected = new Set([appName]);
const fields = {
  AppBox: {},
  AppCheckBox: {},
  MaintenanceCheckBox: {...maintenanceForm?.initial},
  AssistantBox: {},
  AssistantCheckBox: {checked: false, toggled: signal()},
  ClaudeBox: {},
  ClaudeCheckBox: {checked: false, toggled: signal()},
  CopilotBox: {},
  CopilotCheckBox: {checked: false, toggled: signal()},
  VoiceBox: {},
  VoiceCheckBox: {checked: false, toggled: signal()},
  FolderBox: {},
  LicenseCheckBox: {checked: false, toggled: signal()},
  LicenseLink: {},
  ShortcutBox: {},
  ShortcutCheckBox: {toggled: signal()},
  NoticeBox: {},
  NoticeLabel: {},
  SpaceLabel: {},
  TargetDirectoryLineEdit: {text: '/synthetic-target', textChanged: signal(), editingFinished: signal()},
  MessageLabel: {},
};

const sizeLabels = () => Object.fromEntries(['DownloadHead', 'DiskHead',
  ...['App', 'Maintenance', 'Assistant', 'Claude', 'Copilot', 'Voice'].flatMap(row => [row + 'DownloadLabel', row + 'DiskLabel'])]
  .map(name => [name, {}]));
Object.assign(fields, sizeLabels());

const frameworkPages = [
  'Introduction', 'TargetDirectory', 'ComponentSelection', 'LicenseAgreement',
  'StartMenuDirectory', 'ReadyForInstallation', 'PerformInstallation', 'Finished',
];
const pages = Object.fromEntries(frameworkPages.map(name => [name + 'Page', {
  entered: signal(), left: signal(), title: name, subTitle: '', fields: name === 'TargetDirectory' ? fields : {},
}]));
pages.DynamicAssistantForm = {
  fields: {
    AppBox: {}, AssistantBox: {}, AssistantCheckBox: {toggled: signal()}, ClaudeBox: {},
    ClaudeCheckBox: {toggled: signal()}, CopilotBox: {}, CopilotCheckBox: {toggled: signal()},
    VoiceBox: {}, VoiceCheckBox: {toggled: signal()}, LicenseBox: {}, ShortcutBox: {},
    NoticeBox: {}, NoticeLabel: {}, SpaceBox: {},
  },
};
const changeFields = pages.DynamicAssistantForm.fields;
Object.assign(changeFields, sizeLabels(), {SpaceLabel: {}});
pages.IntroductionPage.fields.MessageLabel = {};
pages.FinishedPage.fields.MessageLabel = {};
const summary = pages.ReadyForInstallationPage.fields = {
  InstallComponentsWidget: {visible: true},
  UninstallComponentsWidget: {visible: true},
  RemoveAllMsgLabel: {},
};
const buttonClicks = [];
const metadata = new Map();
const visibility = new Map();
const embedded = [];
const extraPages = [];
const updaterReset = signal();
let mode = 'install';
// Bytes on the disk, then in the download. Every text below is worked out from these by hand.
const records = [
  [appName, 'AppCheckBox', 'EasyDiffraction', 'Analyze a fixture crystal structure.', 123500000, 61700000],
  [assistantName, 'AssistantCheckBox', 'ChatGPT', 'ChatGPT fixture description.', 27500000, 13800000],
  ...(carriesClaude ? [[claudeName, 'ClaudeCheckBox', 'Claude', 'Claude fixture description.', 40000000, 20300000]] : []),
  [copilotName, 'CopilotCheckBox', 'GitHub Copilot', 'Copilot fixture description.', 60000000, 30600000],
  [voiceName, 'VoiceCheckBox', 'Voice input for AI assistant', 'Voice fixture description.',
    unknownVoice ? '' : 190000000, unknownVoice ? '' : 95200000],
  ...(carriesMaintenance ? [[maintenanceName, 'MaintenanceCheckBox',
    'Maintenance Tool', 'Updates the fixture in place.', 18000000, 4200000]] : []),
];
// What the installation there wrote down, an older version with other sizes than the repository's.
const installedRecord = `<Packages>
  <Package><Name>${appName}</Name><Size>120000000</Size></Package>
  <Package><Name>${assistantName}</Name><Size>26000000</Size></Package>
  ${carriesMaintenance ? '<Package><Name>' + maintenanceName + '</Name><Size>17000000</Size></Package>' : ''}
</Packages>`;
const components = records.map(([name, , displayName, description, disk, download]) => ({
  name,
  fromOnlineRepository: !offline,
  get installed() { return mode !== 'install' && [appName, assistantName, maintenanceName].includes(name); },
  value(key) {
    return {
      DisplayName: displayName, Description: description,
      UncompressedSize: String(disk), CompressedSize: String(download),
    }[key];
  },
  installationRequested() { return mode === 'update' ? name === appName : selected.has(name) && !this.installed; },
  updateRequested: () => false,
  uninstallationRequested() { return mode === 'maintenance' && this.installed && !selected.has(name); },
}));

const buttons = {
  NextButton: 'Next', BackButton: 'Back', CommitButton: 'Commit', FinishButton: 'Finish', CancelButton: 'Cancel',
};
const pageIds = {
  Introduction: 'introduction', TargetDirectory: 'directory', ComponentSelection: 'components',
  LicenseCheck: 'license', StartMenuSelection: 'start-menu', ReadyForInstallation: 'ready',
  PerformInstallation: 'progress', InstallationFinished: 'done',
};
const pagesById = new Map([
  [pageIds.Introduction, pages.IntroductionPage],
  [pageIds.TargetDirectory, pages.TargetDirectoryPage],
  [pageIds.ReadyForInstallation, pages.ReadyForInstallationPage],
  [pageIds.PerformInstallation, pages.PerformInstallationPage],
  [pageIds.InstallationFinished, pages.FinishedPage],
]);
const host = {
  buttons, console, systemInfo: {kernelType: 'linux'},
  QInstaller: {...pageIds, Success: 'success'},
  QMessageBox: {Yes: 'Yes'},
  Qt: {callLater: handler => queueMicrotask(handler)},
  component: {
    name: assistantName,
    get installed() { return mode !== 'install'; },
    fromOnlineRepository: !offline,
    value: key => components.find(({name}) => name === assistantName).value(key),
    userInterface: () => mode === 'install' ? pages.TargetDirectoryPage : pages.DynamicAssistantForm,
  },
  installer: {
    status: 'success', isInstaller: () => mode === 'install',
    isUninstaller: () => mode === 'remove', isUpdater: () => mode === 'update',
    isPackageManager: () => mode === 'maintenance',
    isCommandLineInstance: () => mode === 'cli',
    hasAdminRights: () => false,
    setPackageManager() { mode = 'maintenance'; },
    setUpdater() { mode = 'update'; },
    setDefaultPageVisible(name, value) { visibility.set(name, value); },
    setMessageBoxAutomaticAnswer() {},
    environmentVariable: () => '',
    fileExists: path => path === '/synthetic-target' || path === fields.TargetDirectoryLineEdit.text,
    readFile: path => path === '/synthetic-target/components.xml' ? installedRecord : '',
    setTemporaryRepositories: (repositories, replace) => {
      assert.ok(Array.isArray(repositories) && typeof replace === 'boolean',
        'Temporary repositories must use the IFW array and replacement flag');
    },
    execute(command) {
      assert.equal(command, '/bin/df', 'Only an available-space query is required');
      return ['Filesystem 1024-blocks Used Available Capacity Mounted on\n/dev/test 4000000 0 4000000 0% /', 0];
    },
    executeDetached() {},
    value: (key, fallback = '') => metadata.get(key) ?? fallback,
    setValue(key, value) { metadata.set(key, value); },
    components: () => components,
    componentByName: name => components.find(entry => entry.name === name) ?? null,
    versionMatches: (candidate, requirement) =>
      candidate.localeCompare(requirement.slice(1), 'en', {numeric: true}) < 0,
    selectComponent: name => selected.add(name),
    deselectComponent: name => selected.delete(name),
    addWizardPageItem: (_component, form, page) => embedded.push([form, page]),
    addWizardPage: (_component, form, page) => extraPages.push([form, page]),
    installationFinished: signal(), updateFinished: signal(), uninstallationFinished: signal(),
    finishUpdaterComponentsReset: updaterReset,
    statusChanged: signal(), currentPageChanged: signal(),
    titleMessageChanged: {connect() {}},
  },
  gui: {
    showSettingsButton() {},
    setWizardPageButtonText(page, button, text) { metadata.set(page + button, text); },
    pageWidgetByObjectName: name => pages[name] ?? null,
    pageByObjectName: name => pages[name] ?? null,
    pageById: id => pagesById.get(id) ?? null,
    findChild: (page, name) => Object.values(page.fields ?? {}).find(field => field.objectName === name)
      ?? (page.fields?.[name]?.objectName ? null : page.fields?.[name]) ?? null,
    findChildren: () => [],
    clickButton: button => buttonClicks.push(button),
  },
};
metadata.set('TargetDir', '/synthetic-target');
// The Framework runs each script by itself, so neither sees the other's names.
const context = createContext({...host});
const componentContext = createContext({...host});
runInContext(scripts.controller, context, {filename: 'Installer.qs'});
runInContext(scripts.assistant, componentContext, {filename: 'assistantscript.qs'});
// The sizes of one row as the page shows them: download, then disk.
const sizes = (page, row) => [page[row + 'DownloadLabel'].text, page[row + 'DiskLabel'].text];
// What the summary page lists, row by row, its heads first and its line of sums apart.
function summaryList() {
  const text = summary.RemoveAllMsgLabel.text.replaceAll('&nbsp;', ' ');
  const rows = [...text.matchAll(/<tr>(.*?)<\/tr>/g)].map(([, row]) =>
    [...row.matchAll(/<td[^>]*>(.*?)<\/td>/g)].map(([, cell]) => cell).filter(cell => cell !== '' && !/^<img/.test(cell)));
  for (const [cell] of text.matchAll(/<td width="105"[^>]*>/g))
    assert.match(cell, /align="right"/, 'Both size columns of the summary are right aligned');
  const sums = /<p[^>]*>([^<]*(?:download|disk|freed)[^<]*)<\/p>/.exec(text);
  return {sums: sums ? sums[1] : '', rows};
}
const online = ([download, disk]) => offline ? [disk] : [download, disk];
const space = (download, disk) => (offline ? '' : download + ' to download, ') + disk + ' on disk (4.1 GB available)';
// The installer's own program of 20.0 MB is the tool. Its component, where there is one, adds 4.2 and 18.0 MB.
const withTool = (alone, component) => carriesMaintenance ? component : alone;

if (process.argv.includes('--older-controller')) {
  // An installed tool of an older release keeps its controller and gets this script and form from the repository.
  assert.equal(runInContext('typeof componentRows', context), 'undefined', 'The older controller knows no list');
  mode = 'maintenance';
  selected.add(assistantName);
  const older = runInContext('new Controller()', context);
  older.IntroductionPageCallback();
  runInContext('new Component()', componentContext);
  assert.deepEqual(extraPages, [['AssistantForm', 'ready']], 'Change components gets the new form');
  assert.deepEqual(sizes(changeFields, 'App'), ['installed', '120.0 MB'], 'The app shows what it takes now');
  assert.deepEqual(sizes(changeFields, 'Maintenance'), ['installed', '20.0 MB'], 'The tool shows its own program');
  assert.deepEqual(sizes(changeFields, 'Assistant'), ['installed', '26.0 MB'], 'ChatGPT shows what it takes now');
  assert.deepEqual(sizes(changeFields, 'Copilot'), ['30.6 MB', '60.0 MB'], 'An absent assistant shows both sizes');
  assert.deepEqual(sizes(changeFields, 'Voice'), ['95.2 MB', '190.0 MB'], 'Absent voice input shows both sizes');
  assert.equal(changeFields.ClaudeBox.visible, carriesClaude, 'The Claude row follows component availability');
  if (carriesClaude)
    assert.deepEqual(sizes(changeFields, 'Claude'), ['20.3 MB', '40.0 MB'], 'Claude shows both sizes');
  assert.ok(changeFields.DownloadHead.visible && changeFields.CopilotDownloadLabel.visible,
    'The Download column shows, as the older tool downloads from the repository');
  for (const name of ['LicenseBox', 'ShortcutBox', 'NoticeBox'])
    assert.equal(changeFields[name].visible, false, 'Changing components asks nothing about installing');
  assert.equal(changeFields.AssistantCheckBox.checked, true, 'An installed assistant starts ticked');
  assert.equal(changeFields.CopilotCheckBox.checked, false, 'An absent assistant starts unticked');
  changeFields.CopilotCheckBox.toggled.emit(true);
  changeFields.AssistantCheckBox.toggled.emit(false);
  assert.deepEqual([...selected], [appName, copilotName], 'The boxes add and remove their components');
  older.ReadyForInstallationPageCallback();
  older.PerformInstallationPageCallback();
  older.FinishedPageCallback();
  process.exit(0);
}

const wizard = runInContext('new Controller()', context);
runInContext('new Component()', componentContext);
assert.deepEqual(embedded.splice(0), [['ProgressForm', 'progress'], ['DoneForm', 'done'], ['AssistantForm', 'directory']],
  'The progress, launch and choice forms belong to Installing, Done and Install');
assert.equal(pages.PerformInstallationPage.title, '', 'Installing starts without a default page header');
assert.equal(metadata.get('directoryNext'), 'Install', 'The folder page offers the Install action');
assert.equal(visibility.get('components'), false, 'The default component tree is never a wizard stop');
assert.equal(visibility.get('start-menu'), false, 'The Start menu page is absent');
wizard.IntroductionPageCallback();
assert.deepEqual(buttonClicks.splice(0), ['Next'], 'Introduction passes without a visible choice');
wizard.TargetDirectoryPageCallback();
if (maintenanceForm) {
  const expected = records.map(([, row, , description]) => [row, description]);
  if (!carriesMaintenance)
    expected.push(['MaintenanceCheckBox', maintenanceForm.description]);
  for (const [row, description] of expected) {
    assert.equal(fields[row].toolTip, description, row + ' exposes its component description on hover');
    assert.equal(fields[row].accessibleDescription, description,
      row + ' exposes its component description to assistive technology');
  }
}
assert.deepEqual(buttonClicks, [], 'Install waits for the user on the first stop');
assert.equal(fields.AssistantCheckBox.checked, true, 'ChatGPT starts selected');
assert.equal(fields.AssistantCheckBox.text, 'ChatGPT', 'The first assistant row is ChatGPT');
assert.equal(fields.CopilotCheckBox.checked, false, 'GitHub Copilot starts unselected');
assert.equal(fields.CopilotCheckBox.text, 'GitHub Copilot', 'The Copilot row names it');
assert.equal(fields.CopilotBox.visible, true, 'A carried assistant has its row');
assert.equal(fields.ClaudeBox.visible, carriesClaude, 'The Claude row follows component availability');
if (carriesClaude) {
  assert.equal(fields.ClaudeCheckBox.checked, false, 'Claude starts unselected');
  assert.equal(fields.ClaudeCheckBox.text, 'Claude', 'The Claude row names it');
  assert.deepEqual(sizes(fields, 'Claude'), [offline ? '\u2013' : '20.3 MB', '40.0 MB'], 'Claude has its own sizes');
}
assert.deepEqual(sizes(fields, 'App'), [offline ? '\u2013' : '61.7 MB', '123.5 MB'], 'The app row shows its own sizes');
assert.deepEqual(sizes(fields, 'Maintenance'), withTool(['\u2013', '20.0 MB'], [offline ? '\u2013' : '4.2 MB', '38.0 MB']),
  'Without a component the installer writes the tool from itself, without a download');
assert.deepEqual(sizes(fields, 'Assistant'), [offline ? '\u2013' : '13.8 MB', '27.5 MB'], 'ChatGPT shows its own sizes');
assert.deepEqual(sizes(fields, 'Copilot'), [offline ? '\u2013' : '30.6 MB', '60.0 MB'],
  'Each assistant row shows its own sizes');
for (const name of ['DownloadHead', 'AppDownloadLabel', 'VoiceDownloadLabel'])
  assert.equal(fields[name].visible, !offline, 'Only an installer that downloads has a Download column');
assert.equal(fields.VoiceCheckBox.checked, false, 'Voice input starts unselected');
assert.equal(fields.VoiceBox.visible, true, 'A carried voice component has its row, below the assistants');
assert.equal(fields.VoiceCheckBox.text, 'Voice input for AI assistant', 'The voice row takes its component name');
assert.deepEqual(sizes(fields, 'Voice'), [offline || unknownVoice ? '\u2013' : '95.2 MB', unknownVoice ? '\u2013' : '190.0 MB'],
  'The voice row shows its own sizes, a dash for one nobody knows');
// App 61.7 and ChatGPT 13.8 to download; app 123.5, tool 20.0 and ChatGPT 27.5 on the disk.
assert.equal(fields.SpaceLabel.text, withTool(space('75.5 MB', '171.0 MB'), space('79.7 MB', '189.0 MB')), 'The sums count only the ticked components');
assert.match(fields.LicenseLink.text, /https:\/\/www\.gnu\.org\/licenses\/gpl-3\.0\.html/, 'The checkbox has a link to the GPL');

fields.LicenseCheckBox.checked = false;
wizard.ReadyForInstallationPageCallback();
assert.deepEqual(buttonClicks.splice(0), ['Back'], 'An unchecked license returns to Install without committing');
assert.equal(fields.NoticeBox.visible, true, 'The refusal displays its explanation on the Install page');
assert.match(fields.NoticeLabel.text, /accept.*license/i, 'The refusal names the unmet license choice');

fields.VoiceCheckBox.checked = true;
fields.VoiceCheckBox.toggled.emit(true);
// With voice input, 95.2 and 190.0 more. A sum that holds an unknown size is not said.
assert.equal(fields.SpaceLabel.text, unknownVoice ? '' : withTool(space('170.7 MB', '361.0 MB'), space('174.9 MB', '379.0 MB')), 'Ticking voice input adds its bytes');
fields.VoiceCheckBox.checked = false;
fields.VoiceCheckBox.toggled.emit(false);
fields.AssistantCheckBox.checked = false;
fields.AssistantCheckBox.toggled.emit(false);
assert.equal(fields.SpaceLabel.text, withTool(space('61.7 MB', '143.5 MB'), space('65.9 MB', '161.5 MB')), 'Unticking the assistant removes its bytes');
pages.TargetDirectoryPage.left.emit();
assert.deepEqual([...selected], [appName], 'Unticking excludes the assistant from the actual component request');
fields.LicenseCheckBox.checked = true;
wizard.ReadyForInstallationPageCallback();
assert.deepEqual(buttonClicks.splice(0), ['Commit'], 'An accepted license permits commit');
const heads = online(['Download', 'On disk']);
const appRow = ['EasyDiffraction', ...online(['61.7 MB', '123.5 MB'])];
const toolRow = ['Maintenance Tool', ...online(withTool(['\u2013', '20.0 MB'], ['4.2 MB', '38.0 MB']))];
const assistantRow = ['ChatGPT', ...online(['13.8 MB', '27.5 MB'])];
const claudeRow = ['Claude', ...online(['20.3 MB', '40.0 MB'])];
const copilotRow = ['GitHub Copilot', ...online(['30.6 MB', '60.0 MB'])];
assert.deepEqual(summaryList(), {sums: withTool(space('61.7 MB', '143.5 MB'), space('65.9 MB', '161.5 MB')), rows: [heads, appRow, toolRow]},
  'The summary lists the app and its tool with their sizes');
assert.doesNotMatch(summary.RemoveAllMsgLabel.text, /ChatGPT|Claude|Copilot/, 'The summary omits the unchecked assistants');
assert.equal(summary.InstallComponentsWidget.visible, false, 'The install component tree is hidden from the summary');
assert.equal(summary.UninstallComponentsWidget.visible, false, 'The uninstall component tree is hidden from the summary');

fields.AssistantCheckBox.checked = true;
fields.AssistantCheckBox.toggled.emit(true);
pages.TargetDirectoryPage.left.emit();
wizard.ReadyForInstallationPageCallback();
assert.deepEqual([...selected], [appName, assistantName], 'Ticking selects the assistant at commit');
assert.deepEqual(summaryList(), {sums: withTool(space('75.5 MB', '171.0 MB'), space('79.7 MB', '189.0 MB')), rows: [heads, appRow, toolRow, assistantRow]},
  'The summary lists the selected assistant with its sizes');

assert.deepEqual(buttonClicks.splice(0), ['Commit'], 'The summary advances directly to Installing');

fields.CopilotCheckBox.checked = true;
fields.CopilotCheckBox.toggled.emit(true);
assert.equal(fields.SpaceLabel.text, withTool(space('106.1 MB', '231.0 MB'), space('110.3 MB', '249.0 MB')), 'Ticking Copilot adds its bytes');
pages.TargetDirectoryPage.left.emit();
wizard.ReadyForInstallationPageCallback();
buttonClicks.splice(0);
assert.deepEqual([...selected], [appName, assistantName, copilotName], 'Each ticked assistant is requested');
assert.deepEqual(summaryList().rows, [heads, appRow, toolRow, assistantRow, copilotRow],
  'The summary lists the assistants in the rows\' order');
assert.ok(!selected.has(claudeName), 'An unchecked or absent Claude component is never requested');

if (carriesClaude) {
  fields.ClaudeCheckBox.checked = true;
  fields.ClaudeCheckBox.toggled.emit(true);
  assert.equal(fields.SpaceLabel.text, withTool(space('126.4 MB', '271.0 MB'), space('130.6 MB', '289.0 MB')), 'Every selected assistant adds its own bytes');
  pages.TargetDirectoryPage.left.emit();
  wizard.ReadyForInstallationPageCallback();
  buttonClicks.splice(0);
  assert.deepEqual([...selected].sort(), [appName, assistantName, claudeName, copilotName].sort(),
    'All three assistants can be installed together');
  assert.deepEqual(summaryList().rows, [heads, appRow, toolRow, assistantRow, claudeRow, copilotRow],
    'The summary lists all selected providers in page order');
}

wizard.PerformInstallationPageCallback();
wizard.FinishedPageCallback();
assert.deepEqual(buttonClicks, [], 'The progress and Done pages add no intermediate choice or component tree');

for (mode of ['maintenance', 'update', 'remove', 'cli']) {
  // Each tool starts from what is installed.
  selected.clear();
  selected.add(appName).add(assistantName).add(maintenanceName);
  const controller = mode === 'cli' ? null : runInContext('new Controller()', context);
  runInContext('new Component()', componentContext);
  assert.deepEqual(embedded.splice(0), mode === 'cli' ? [] : [['ProgressForm', 'progress'], ['DoneForm', 'done']],
    'Graphical modes embed the progress and launch forms on Installing and Done');
  const hasAssistantChoice = mode === 'maintenance';
  assert.deepEqual(extraPages.splice(0), hasAssistantChoice ? [['AssistantForm', 'ready']] : [],
    'Change components offers an assistant choice; Update goes directly to its summary');
  if (controller) {
    controller.IntroductionPageCallback();
    if (hasAssistantChoice) {
      controller.DynamicAssistantFormCallback();
      assert.equal(changeFields.SpaceLabel.text, '\u00a0', 'Nothing changed says nothing and keeps its place');
      const turn = (row, checked) => {
        changeFields[row + 'CheckBox'].checked = checked;
        changeFields[row + 'CheckBox'].toggled.emit(checked);
      };
      turn('Assistant', false);
      assert.equal(changeFields.SpaceLabel.text, '26.0 MB freed (4.1 GB available)', 'Removing ChatGPT frees what it took');
      turn('Copilot', true);
      assert.equal(changeFields.SpaceLabel.text, offline ? '60.0 MB on disk, 26.0 MB freed (4.1 GB available)'
        : '30.6 MB to download, 60.0 MB on disk, 26.0 MB freed (4.1 GB available)', 'The line says each part of the change');
      const dash = offline ? '\u2013' : null;
      assert.deepEqual(sizes(changeFields, 'App'), ['installed', '120.0 MB'], 'The app shows what it takes now');
      assert.deepEqual(sizes(changeFields, 'Maintenance'), ['installed', withTool('20.0 MB', '37.0 MB')],
        'The tool shows its own program');
      assert.deepEqual(sizes(changeFields, 'Assistant'), ['installed', '26.0 MB'], 'ChatGPT is there until applied');
      assert.deepEqual(sizes(changeFields, 'Copilot'), [dash ?? '30.6 MB', '60.0 MB'], 'An absent part shows both sizes');
      assert.deepEqual(sizes(changeFields, 'Voice'), unknownVoice ? ['\u2013', '\u2013'] : [dash ?? '95.2 MB', '190.0 MB'],
        'Absent voice input shows both sizes');
      assert.equal(changeFields.DownloadHead.visible, true, 'Changing components always has both columns');
      assert.equal(changeFields.ClaudeBox.visible, carriesClaude);
      if (carriesClaude)
        assert.deepEqual(sizes(changeFields, 'Claude'), [dash ?? '20.3 MB', '40.0 MB'], 'Claude shows both sizes');
    }
    controller.ReadyForInstallationPageCallback();
    if (mode === 'maintenance')
      assert.deepEqual(summaryList(), {
        sums: (offline ? '' : '30.6 MB to download, ') + '60.0 MB on disk, 26.0 MB freed',
        rows: [['Download', 'On disk'], ['ChatGPT', 'installed', '26.0 MB'],
          ['GitHub Copilot', offline ? '\u2013' : '30.6 MB', '60.0 MB']],
      }, 'The changes are listed once each, what is removed still installed');
    if (mode === 'maintenance')
      assert.deepEqual([...summary.RemoveAllMsgLabel.text.matchAll(/edi\/((?:un)?checked)-disabled/g)].map(found => found[1]),
        ['unchecked', 'checked'], 'What is removed has an empty box and what is added a ticked one');
    if (mode === 'update')
      assert.deepEqual(summaryList(), {
        sums: (offline ? '' : '61.7 MB to download, ') + '123.5 MB on disk (4.1 GB available)',
        rows: [['Download', 'On disk'], ['EasyDiffraction', offline ? '\u2013' : '61.7 MB', '123.5 MB']],
      }, 'An update lists the new version with its own sizes');
    controller.PerformInstallationPageCallback();
    controller.FinishedPageCallback();
  }
}

mode = 'update';
const offers = [
  ['26.18.1', '26.18', false],
  ['26.18.10', '26.18.2', false],
  ['26.18.1', '26.19', true],
  ['26.18', '26.18', true],
  ['2026.11.31', '26.18', true],
].map(([installed, candidate, expected]) => ({
  installed, candidate, expected, available: true,
  value(key) { return key === 'Version' ? this.candidate : this.installed; },
  setUpdateAvailable(available) { this.available = available; },
}));
updaterReset.emit(offers);
for (const offer of offers)
  assert.equal(offer.available, offer.expected,
    `Checksum update from ${offer.installed} to ${offer.candidate} is filtered only when it would downgrade`);
