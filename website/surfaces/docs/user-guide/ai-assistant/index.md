---
template: gui.html
---

# AI assistant

EasyDiffraction is ready for AI assistants. The desktop app has an assistant built in, which works in your open project. ChatGPT or Claude, in their desktop apps or command-line tools, can write a notebook or a project for you from your own files: a structure and a measured pattern become a fit set up in stages, which you then run, check and change.

| Where | Built-in assistant | Your own assistant | Notes |
| --- | :---: | :---: | --- |
| Desktop app | <span role="img" aria-label="Available: built into the desktop app" title="Available: built into the desktop app">:status-available:</span> | <span role="img" aria-label="Available: open the project it writes" title="Available: open the project it writes">:status-available:</span> | The built-in assistant is an optional part of the desktop app and needs a ChatGPT, Claude or GitHub Copilot account. |
| Web app | <span role="img" aria-label="Not available: the browser has no built-in assistant" title="Not available: the browser has no built-in assistant">:fa5-times-circle:</span> | <span role="img" aria-label="Available: open the project it writes" title="Available: open the project it writes">:status-available:</span> | The browser has no built-in assistant; open the project your own assistant writes. |
| Python | <span role="img" aria-label="Not available: no built-in assistant in Python" title="Not available: no built-in assistant in Python">:fa5-times-circle:</span> | <span role="img" aria-label="Available: it writes a notebook" title="Available: it writes a notebook">:status-available:</span> | Your own assistant writes a Jupyter notebook ready to run. |
| Command line | <span role="img" aria-label="Not available: no built-in assistant on the command line" title="Not available: no built-in assistant on the command line">:fa5-times-circle:</span> | <span role="img" aria-label="Available: it writes a project" title="Available: it writes a project">:status-available:</span> | Your own assistant writes a project ready for `edi fit`. |

## Built-in assistant (desktop app)

The desktop app's assistant can explain a fit, suggest which parameters to fit next, and carry out supported actions in your open project. The [Fit with the AI assistant](../../application/tutorials/assistant.md) tutorial follows one run.

<!-- assistant-result -->
<figure class="gui-figure" data-gui-figure>
<a class="gui-image-link" href="../../assets/gui/assistant/assistant-fitted.webp?v=4ee14f474b42" data-gui-dark="125ecf5bcec3" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Answer, and the assistant fits the structure"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Answer, and the assistant fits the structure"><title>Answer, and the assistant fits the structure</title><defs><clipPath id="gui-clip-assistant-fitted-overview"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/assistant/assistant-fitted.webp?v=4ee14f474b42" data-gui-dark="125ecf5bcec3" width="1480" height="800" clip-path="url(#gui-clip-assistant-fitted-overview)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="assistant-fitted-overview-1" data-gui-area="sidebar" data-gui-parts="[[784,133,682,481]]" d="M785.000 138.000 Q785.000 134.000 789.000 134.000 L1461.000 134.000 Q1465.000 134.000 1465.000 138.000 L1465.000 609.000 Q1465.000 613.000 1461.000 613.000 L789.000 613.000 Q785.000 613.000 785.000 609.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[812.359375,0,67.84375,77]]" d="M813.359 5.000 Q813.359 1.000 817.359 1.000 L875.203 1.000 Q879.203 1.000 879.203 5.000 L879.203 72.000 Q879.203 76.000 875.203 76.000 L817.359 76.000 Q813.359 76.000 813.359 72.000 Z" /></svg></a>

</figure>

The assistant after it fitted La₀.₅Ba₀.₅CoO₃ on HRPT ([the tutorial](../../application/tutorials/assistant.md)).
<!-- /assistant-result -->

### Install and connect

1. In the [desktop installer](../../application/desktop.md#download), tick the providers you use: **AI assistant:
   ChatGPT** (ticked by default), **AI assistant: Claude** or **AI assistant: GitHub Copilot**. To add one to an existing installation, open
   **Preferences → Updates → Open Maintenance Tool**, choose **Add or remove components**, tick it, then restart the
   application. A testing release offers only ChatGPT in its online installer and Maintenance Tool. To use Claude or
   GitHub Copilot with it, install from its offline installer, attached to the release, or use the stable release.
2. Open a project workflow page and select the robot button in the toolbar.
3. Select **Connect**, then **Add account**. In **Connect assistant**, choose the provider, select **Connect** and
   complete the sign-in in your browser. The assistant needs an internet connection and an account with that
   provider.

Later, **Connect** opens the account table: it lists your accounts and marks the active one. Pick an account there to
connect it, or **Add account** for a new one. Each row has its own button. **Sign out** signs that account out. A
GitHub Copilot account, and a ChatGPT login you already had in the Codex command-line tool, show **Remove from edi**
instead. It removes the account from EasyDiffraction only: GitHub's sign-in stays in your system keychain until you
remove it there or revoke it on GitHub, and the Codex tool stays signed in. Each account keeps its own conversations.

Each provider uses your own plan, and EasyDiffraction asks for no API key:

- **ChatGPT** uses your ChatGPT plan’s Codex allowance. Model access and usage limits depend on the plan and workspace
  settings. OpenAI offers limited Codex access on some free accounts. Your account’s model access determines whether
  you need a paid subscription. [OpenAI plans and usage limits](https://learn.chatgpt.com/docs/pricing)
- **Claude** signs in with your Claude plan, or uses your own Anthropic key when one is set in your environment.
- **GitHub Copilot** signs in with GitHub. Personal and business seats work, and so do GitHub Enterprise Cloud hosts
  (`<name>.ghe.com`); GitHub Enterprise Server does not. On Linux the Copilot program needs OpenSSL 3 from the system.

In the web app the robot button opens a note about the desktop app instead: the browser has no built-in assistant.

### Work with your project

Ask a question about the open project or describe the result you want. For example, ask which
parameters to fit first and why, or ask the assistant to fit the background and inspect the
residual before fitting the peak profile.

The assistant asks for missing facts about the measurement, such as the radiation or wavelength. When you
ask it to fit, EasyDiffraction runs the same checked sequence for a given project and set of constraints
with ChatGPT, Claude or GitHub Copilot. The stages follow the experiment type, including powder and
single-crystal data, at constant wavelength or time of flight. The result card shows the stages and the
values from the fit. Use the [scan fitting controls](../../application/analysis/sequential-fit.md) for a series of measurements.

When EasyDiffraction asks for approval to share project information or attached files, review the
selection before continuing. Use **Stop** to interrupt ongoing work.

Inspect the resulting pattern and fitted parameters before relying on the result. The
[fit quality guide](../analysis-workflow/analysis.md#fit-quality) explains how to assess a fit.

### Show actions

**Show actions**, in the chat's composer, shows each action the assistant takes in the app as it works, on the control it uses. Off, the assistant works in the background and reports in the chat.

### Voice input

Speak to the assistant instead of typing. Voice input is an optional part of the desktop app, about 190 MB. Tick
**Voice input for AI assistants** in the installer, below the assistants. To add it to an existing installation, open
**Preferences → Updates → Open Maintenance Tool**, choose **Add or remove components** and tick it. A testing release
offers it only in its offline installer, attached to the release.

Select the microphone button beside **Send** and speak. Select it again, or pause for two seconds, and the text appears
in the message box at the cursor. It is never sent by itself, so you can correct it first. The × button beside the
microphone, or Esc, cancels. The first time, your system asks whether EasyDiffraction may use the microphone.

Speech is recognised on your computer. The recording stays in memory, is never saved or sent anywhere, and is
discarded once the text is ready. The language is detected from what you say; to fix it, choose it in
**Preferences → AI assistance → Speech language**, which also makes recognition faster.

## Your own assistant

ChatGPT or Claude, in their desktop apps or command-line tools, can write what each interface uses, given the documentation, the tutorials and your files:

- a Jupyter notebook ready to run: the [Python AI assistant tutorial](../../python/tutorials/assistant.md);
- a project to fit with `edi fit`: the [Command line AI assistant tutorial](../../cli/tutorials/assistant.md);
- a project to open in the desktop or web app, as an alternative to the built-in assistant or in its place: the same Command line prompt.

Open a project it returns in the app:

=== ":ed-graphics: Desktop app"

    On **Project**, choose **Open project…**, then **Folder** and select the project folder. You can also drop the folder or its `project.edi` file onto the window.

=== ":ed-online-sources: Web app"

    On **Project**, choose **Open project…**, then **Folder**, or zip the project folder first and choose **Zip archive**. Where the project is kept afterwards depends on the browser; see [Open and save files](../../application/browser.md#open-and-save-files).
