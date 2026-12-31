# The assistant

Use the robot button in the app bar to show or hide the Assistant. It slides over the sidebar, on the same side, and the chart keeps its size. The button to its left brings the sidebar back; in a small window, which shows either the chart or the sidebar, it changes between the two. Hiding it keeps the conversation, the message you were writing and any running work; it does not cancel a fit. The assistant is part of the desktop app; the web app has none.

## Connect

Choose **Connect** to open the **Account** window. Select an account and choose **Connect** beside **Close**; the line under the table names the company that receives its messages and project data, and that **Connect** is your agreement to send them there. **Add account** chooses ChatGPT, Claude or GitHub Copilot and signs in a new account in your system browser. Edi uses your subscription sign-in and does not ask for an API key. Each provider's program comes with the app, so nothing else needs installing.

The model button in the message box shows **Effort** until you are signed in. After connecting, choose a model and a reasoning effort from it; **Auto** leaves the effort to the provider and is the only choice for a model without one. Edi remembers your last model and effort and uses them again when the provider still offers them.

## What is sent, and to whom

Edi names the company that receives your data before anything of the project is sent: in the line under the table of the **Account** window, in the **Connect assistant** window when you add an account, and in the **Approve project information** window when you are connected and the project or the files are new. You agree with **Connect** or **Share project information**. From then on these go to the provider of the connected account (OpenAI for ChatGPT, Anthropic for Claude, GitHub for Copilot):

- your messages;
- a description of the open project: the names of its structures, atoms and experiments, each structure's space group and atoms, the kind and range of each experiment, every parameter with its value and uncertainty, the relations between parameters, and the messages edi shows about the project;
- the names and sizes of the attached files;
- what the assistant reads to answer you: the text of an attached file, measured and calculated data, fit results;
- the text of the skills you have added to edi.

The assistant reads the open project and the attached files only. It cannot run commands or change files by itself, and it can open another file only when you name its location yourself (see Attach files); its changes reach the project through the app's own actions.

To look something up, every assistant first uses edi's own sources: the user guide and the physics reference, which come with the app, and a list of approved papers, which edi fetches from the publisher's site. When those do not answer, the provider's program may search and read public web pages. What it searches for, and the address of a page it reads, then go to that search service or site. The assistant is told to keep measurements and details of your sample out of a search; this is a rule it is given, not a lock. ChatGPT's searches are listed among the steps of the conversation; Claude's and GitHub Copilot's searches and page reads are not.

## How long the approval holds

The approval is for one project, one account and one set of attached files. Edi remembers it for that account on this computer, also after **Disconnect** and after you close the app.

- Changing parameter values keeps it.
- Edi asks again after you open another project, load other measured data, change the space group, add, remove or rename a structure, an atom or an experiment, change an atom's element or its kind of displacement, change the kind of an experiment, attach or remove a file, or change your skills.
- Edi does not ask again for what the assistant does at your request, such as creating the project or attaching the files of a folder you named: the approval moves with it.
- Each account has its own approval; one account's never stands for another's.
- When you start edi again, it connects by itself, and reopens the last conversation, if the project and the files are as they were when the account was last connected. Otherwise it waits for **Connect**.

To stop sharing: **Disconnect** in the **Account** window ends the connection, and nothing more is sent until you connect again. It does not take the approval back: edi may connect by itself the next time it starts, though nothing of the project is sent before your next message. To make edi ask again, use **Sign out**, which signs the account out and forgets its approval; for a GitHub Copilot account or an existing Codex login it reads **Remove from edi**. **New session** starts an empty conversation and takes the attached files off; the approval for the project stays, and the earlier conversation stays under **Sessions**. **Archive session** there takes a conversation off the list; edi cannot bring it back. None of these takes back what the provider has already received: that stays with the provider under the terms of your account.

Conversations are saved on this computer, apart from the project: in the `assistant` folder of edi's own data folder. The conversations of an existing Codex login are kept by the Codex tool in its own folder.

## Attach files

Use **+** to attach files, or drop them on the conversation. Their names and sizes appear above the message, each with a remove control. Attaching a file does not load it into the project or start a fit; the assistant does that when you ask. A binary file cannot be read as text.

On Linux and macOS a line of your message that holds only the location of a file or folder also offers it to the assistant, for example `/data/run12/pattern.xye` or `read ~/data/run12`. The assistant can then attach that file, or the files it can use that lie directly in that folder (not in its subfolders), and read them. They join the attached files without a second question, so name a folder only when all of its files may be sent. A location with spaces needs quotes around it. A location inside a sentence or in a code block does nothing, and on Windows a location in a message is never used.

## Work with it

Ask about the project. When the assistant proposes a plan of trial fits, look at it before you approve: the approval covers the parameter groups and the number of trials shown. The assistant tries its changes in the open project itself, where you can watch them. A trial that is rejected, stopped or refused goes back to the last accepted fit. An edit of your own or a Save ends the trial and keeps the project as it is then. **Stop** ends the assistant's current work. Fitting by hand stays available.

You can send a message while the assistant is working. A message sent while it runs a fit or another app action waits above the message box and is sent, in order, once that action has finished; its × control takes it back into the message box. A waiting message is never sent into another conversation: if the conversation changes first, or the message is refused when its turn comes, it returns to the message box with the reason shown.

The chevrons in the message box step through your earlier messages. **Usage** shows what the provider reports about your plan's limits, and says so when it reports none.

When you ask it to create a project or run a fit, the assistant makes those changes and saves the project without a further prompt, and **Undo** reverses the fit. It asks you, with a question card or an approval, when it needs a decision only you can make, such as a fact about the sample or a plan of trial fits.


## ChatGPT, Claude or GitHub Copilot

The desktop assistant works with any of three providers. The installer offers each provider this release includes
as its own checkbox, **AI assistant: ChatGPT**, **AI assistant: Claude** and **AI assistant: GitHub Copilot**
(ChatGPT is ticked by default); add or remove one later with the Maintenance Tool and restart the
app. A testing release offers only ChatGPT in its online installer and Maintenance Tool; Claude and GitHub Copilot
come with its offline installer, attached to the release, or with the stable release. Each provider runs its own
program, bundled with the app, and signs you in its own way. Edi does not read or keep your password or tokens and offers no
API-key entry: the provider's program keeps the sign-in, and a code you paste from a sign-in page is passed on to it.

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

When you ask for a fit, every assistant runs edi's [Auto fit](auto-fit.md) and shows its result as a card in the
conversation: see [The assistant during a fit](the-assistant-during-a-fit.md).

A microphone button sits beside Send. Select it and speak: blue dots beside it move while it listens and rise with your voice. Select it again, or pause for two seconds, and the recognised text is inserted at the cursor in the message box, never sent by itself. Esc cancels. Recognition runs on this computer with a local Whisper model (ADR-0107): the recording stays in memory and is never saved or sent. **Speech language** in the AI assistance preferences is English unless you choose another language or detection. Voice input is an optional component, offered below the assistants in the installer and, for stable releases, by the Maintenance Tool: without it, the microphone opens a note saying how to add it to your installation.

## Try the assistant

Open a project and choose the robot button. Use **+** to add any files you want it to read, then **Connect**:
select an account and choose **Connect**, or add one with **Add account**. Once it is connected, send “Hello”. Ask it, for example, to look at a CIF and its
measured data and say which values are still missing. You can send a follow-up while it is working, and **Stop** ends
the current turn.
