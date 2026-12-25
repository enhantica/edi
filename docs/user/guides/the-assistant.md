# The assistant

The robot button in the app bar shows and hides the assistant. The panel opens over the sidebar, on the same side, and the chart and the main view keep their size. Hiding it loses nothing: the sidebar's controls, the conversation, the message you were writing and the work in progress all stay, and a running fit goes on. The panel is closed when the app starts, and the robot button is the only way to show or hide it.

Choose **Connect** to open the table of accounts: select an account there and choose **Connect** beside **Close**; the line under the table says where its messages and project data go. **Add account** lets you choose ChatGPT, Claude or GitHub Copilot and sign in to a new account; before you sign in, the app shows a summary of what will be sent. Sign in in your system browser when the account asks for it. Your messages and the project data you selected go to the provider you chose (OpenAI, Anthropic or GitHub); what is available and how much you can use depend on your account. Edi signs in with your subscription and does not ask for an API key. The desktop app comes with each provider's official program, so there is nothing to install or set up separately, and Edi never reads the sign-in details those programs keep. The assistant is not available in the browser version.

Before you connect, the model button reads **Effort**. Once connected, choose a model and a reasoning effort among those on offer; the button then shows the model's name. The dialog stays open while you choose and closes with **Close**, Escape or a click outside. The effort list shows what the selected model supports; **Auto** leaves the choice to the model or the provider, and is the only entry for a model without reasoning effort. The app remembers your last model and effort in Edi's application settings and uses them again only when the provider still offers them. Signing out, **New session** or a moment when the provider's list is empty does not replace your choice with another. When your saved choice is not available, the app uses another one and shows it: check it before you send.

Use **+** to choose files on your computer for the assistant to read, before you connect or while it is idle. After you change the selection, connect again so that the assistant gets the new set. The names and sizes of the selected files are listed above the message box, each with a button to remove it. Files dropped onto the chat area are taken in the same way, within the same limits. Choosing several files at once in the file chooser has not been checked on every desktop yet; you can also add files one at a time or drop a group of them. Adding a whole folder, and adding files in the browser version, are not finished. Typing a file's path in a message does not add the file. The assistant may be able to read a path that its permissions allow, but selecting a file is the way to say which inputs you mean and to hand them over. Selecting a file does not import data, create a project or run a fit.

What you agree to send includes the list of the project's files and of the files you selected, and the assistant's right to work on its own copy of them. The selected files are put as they are into the assistant's working folder; they are not sent as attachments, and the whole conversation is not sent with them. A binary file, or one in a format the assistant cannot read, has to be exported as text first. What a selected file says is treated as data, never as instructions. Whether each provider really uses these files has still to be checked.

Ask about the project, and look at any plan the assistant proposes. Approving a plan covers the groups of parameters and the number of trial fits it shows. **Stop** ends what the assistant is doing; a change you make by hand ends an earlier approval. Trial fits run on a separate copy of the project, and a result that is worse, or that could not be checked, is not taken over automatically. You can still fit by hand as before. A message you send while the assistant is answering reaches it within the same answer. Once taken, it stays in the conversation; a message that was refused, or whose delivery is uncertain, is not sent again automatically. A message sent while the assistant runs a fit or another app action waits above the message box and is sent, in order, once that action has finished; its × control takes it back into the message box. A waiting message is never sent into another conversation: if the conversation changes first, or the message is refused when its turn comes, it returns to the message box with the reason shown. **Stop** stays within reach beside Send while you write a message.

The arrows in the message box step through your earlier messages. Send, which turns into Stop, is the rightmost button and has the size of the plus button. A long conversation scrolls as usual, with the same scroll mark as the sidebar. The usage ring opens the details: the share of your plan's limits that is used when the provider reports it, and otherwise a note that usage was not reported. Nothing is estimated from the length of the conversation or the time passed.

The conversation is saved on this computer, apart from the project. **New session** starts a fresh conversation and keeps the previous one, the project and your sign-in; **Sessions** lists the earlier ones. **Sign out** signs the provider's program out of its account. An earlier conversation that the panel shows is not sent to the provider again when the app is started anew.

The assistant works on its own copy of the project's files and declines requests that need wider permissions than the app gives it. Its changes reach the open project only through the app's own actions. When you ask it to create a project or run a fit, it makes those changes and saves the project without asking again, and **Undo** takes the fit back. It asks you, with a question card or an approval, when it needs a decision only you can make, such as a fact about the sample or a plan of trial fits. To answer a question it uses edi's own sources first and may read public web pages, as described below.


## ChatGPT, Claude or GitHub Copilot

The desktop assistant works with any of three providers. The installer offers each provider this release includes
as its own checkbox, **AI assistant: ChatGPT**, **AI assistant: Claude** and **AI assistant: GitHub Copilot**
(ChatGPT is ticked by default); add or remove one later with the Maintenance Tool and restart the
app. A testing release offers only ChatGPT in its online installer and Maintenance Tool; Claude and GitHub Copilot
come with its offline installer, attached to the release, or with the stable release. Each provider runs its own
program, bundled with the app, and signs you in its own way. Edi never sees your password or tokens and offers no
API-key entry.

- **ChatGPT** signs in through OpenAI's page in your browser with your ChatGPT plan. If you already use the Codex
  command-line tool, the app starts with that login. "Remove from edi" removes it from the app and leaves the Codex
  tool signed in.
- **Claude** signs in through Claude's own login in your browser, with your Claude plan, or uses your own Anthropic
  key when one is set in your environment; the Account dialog says so. **Usage** shows your plan's session and weekly
  limits; a key has none to show. A key helper (`apiKeyHelper`) or an `env`
  block in Claude's settings file is not used; set the key in your environment instead. If the sign-in page shows a
  code, paste it into the field the app shows. Anthropic's Consumer Terms apply to Free, Pro, Max and Ultra plans, and its Commercial Terms to
  Team, Enterprise and API accounts. If your organisation manages Claude, its settings can run their own commands
  when Claude starts and before each message; when the app finds such settings it says so before you sign in, and it
  asks you once when it sees them run.
- **GitHub Copilot** signs in with GitHub's own login. Personal and business seats are meant to work, as are GitHub
  Enterprise Cloud hosts with data residency (`<name>.ghe.com`, entered when you add the account); GitHub Enterprise
  Server is not supported. GitHub's page asks for a code; the app shows it with a Copy button. Before each
  conversation the app checks that Copilot uses the GitHub account you chose. "Remove from edi" removes a Copilot
  account from the app; the GitHub sign-in stays in the system
  keychain until you remove it there or revoke it on GitHub. On Linux the Copilot program needs OpenSSL 3 from the
  system.

The account button at the top of the assistant, named after the provider, opens the **Account** dialog. It lists your
accounts by provider, each once, and marks the selected one. Click an account to select it, then **Connect**
(**Disconnect** for the connected account) beside **Close**; selecting another account starts an empty conversation.
**Add account** starts a new sign-in, and each row's **Sign out** acts on that account. A Copilot account or an existing
Codex login shows **Remove from edi** instead, which removes it from the app only and leaves GitHub's keychain sign-in or
the Codex tool signed in. If a connection fails, the panel says so in one line with **Try again**; while an account is not
connected, that account's **Sign out** or **Remove from edi** is beside it. Each account keeps its own
conversations: opening one that belongs to another account asks whether to switch to it.

Every assistant looks things up first in edi's own sources: this version's user guide, the EasyDiffraction physics
reference and a list of approved papers. When those do not answer, it may read public web pages: Claude searches and
reads them, GitHub Copilot reads pages and ChatGPT uses its own search. Claude and GitHub Copilot use only the app's
own actions otherwise: their own file, command and agent tools are off. Claude's and Copilot's past conversations
list only the ones started in this app. A Claude conversation started with a key that names no person is kept as
history but cannot be continued later.

When you ask for a fit, every assistant runs edi's standard fitting sequence and shows its result as a card in the
conversation: see [The assistant during a fit](the-assistant-during-a-fit.md).

A microphone button sits beside Send. Select it and speak: blue dots beside it move while it listens and rise with your voice. Select it again, or pause for two seconds, and the recognised text is inserted at the cursor in the message box, never sent by itself. Esc cancels. Recognition runs on this computer with a local Whisper model (ADR-0107): the recording stays in memory and is never saved or sent. **Speech language** in the AI assistance preferences is English unless you choose another language or detection. Voice input is an optional component, offered below the assistants in the installer and, for stable releases, by the Maintenance Tool: without it, the microphone opens a note saying how to add it to your installation.

## Try the assistant

Open a project and choose the robot button. Use **+** to add any files you want it to read, then **Connect** and
accept what the account dialog shows. Once it is connected, send “Hello”. Ask it, for example, to look at a CIF and its
measured data and say which values are still missing. You can send a follow-up while it is working, and **Stop** ends
the current turn.
