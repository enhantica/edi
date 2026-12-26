// SPDX-License-Identifier: BSD-3-Clause
// Runs the installer's scripts with a stand-in for Windows and prints the programs they start.
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {createContext, runInContext} from 'node:vm';

const [root, folder, capture, ...present] = process.argv.slice(2);
const started = [];
const installer = {
  environmentVariable: name => ({SystemRoot: folder, EDI_INSTALLER_CAPTURE: capture})[name] || '',
  value: (name, other) => name === 'RootDir' ? 'C:' : other || '',
  setValue() {}, setDefaultPageVisible() {}, isInstaller: () => true, isUpdater: () => false,
  isPackageManager: () => false, isUninstaller: () => false,
  fileExists: path => /^C:\\?$/.test(path) || path.endsWith('.png') || present.includes(path),
  execute(program, args) {
    started.push(program);
    if (args[0] === 'query')
      return ['    AppsUseLightTheme    REG_DWORD    0x0\r\n', 0];
    return ['\uFEFF4096\r\n', 0];
  },
};
const component = {added: [], addOperation(name, words) { started.push(words[0], words[4]); }, createOperations() {}};
function Any() {}
const scope = name => {
  const context = createContext({
    installer, component, gui: {clickButton() {}}, buttons: {}, console: {log() {}}, QMessageBox: {},
    systemInfo: {kernelType: 'winnt', kernelVersion: '10.0.22631'},
    Component: Any, Controller: Any,
  });
  runInContext(readFileSync(join(root, name), 'utf8'), context);
  return code => runInContext(code, context);
};
const pages = scope('Installer.qs');
const answers = {dark: pages('darkTheme()'), space: String(pages('freeSpace("C:\\\\")'))};
if (capture) {
  pages('notePage("Introduction"); waitForPicture("Introduction", 0, 0, 0)');
  scope('installscript.qs')('holdProgress()');
  scope('assistantscript.qs')('holdProgress()');
}
console.log(JSON.stringify({...answers, started}));
