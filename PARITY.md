# Parity with Hermes HQ

Lookout aims at everything HQ does, rebuilt for Omarchy. This is the feature map from the build plan as a checklist. Each row is **Not started**, **In progress** or **Done**, and a row is Done only when it works on Omarchy and its tests pass.

The HQ sources name folders in HQ's `docs/spec/` and its app code, read 2026-12-17. [docs/upstream.md](docs/upstream.md) records the upstream revision this follows, what HQ 2 adds, and how to check for changes. After Phase 7, chosen HQ 2 features follow as their own rows. Phases are the roadmap's: Phase 0 is the spike, v1 is Phases 0 to 2 (chats and approvals), and Phases 3 to 7 reach full parity.


### Chat

| Status | HQ feature | HQ source | Lookout on Omarchy | Phase |
|---|---|---|---|---|
| In progress: password and Sign in with Nous; several gateways with a switcher; the others stay connected for their approvals; no Connect link or Tailscale check yet | Sign in with Nous, password or token, Connect, Tailscale, Hermes Cloud; several gateways | `01-transport-auth`, `3x-onboarding`, README | Same sign-in methods. Nous's loopback sign-in opens in your browser and returns to Lookout. A gateway switcher in the header. | 0 to 1 |
| In progress: history read from the gateway, painted first from the cache, older pages as you scroll up, Stop | Chat history, streaming replies, Stop, instant open from cache | `03-chat-history`, `04-send-stream-stop`, `ARCHITECTURE.md` | History cached locally, so a chat paints before the gateway answers. Replies stream in as they arrive, and Stop ends one. | 1 |
| In progress: Markdown with lists, links, line breaks and highlighted code, in the theme; math as Unicode (no stacked fractions or matrices yet); no table view | Markdown, highlighted code, math, tables that open as a spreadsheet | README, `3x-transcript` | Qt's Markdown support, highlighted code and math, and tables with an open-as-sheet view. See "Libraries for the harder parts". | 1, tables 3 |
| In progress: tool steps in the Rows style, live and from history (a run row that opens to its steps, file edits on their own row, a details sheet with the command, output and exit code), and thoughts ("Thinking", "Thought for 7 s") that follow the gateway's reasoning setting | Tool steps in five styles, reasoning, subagents, goal and task chips | `1x-activity` | Collapsible tool rows with the same five styles, and an activity shelf above the composer. | 2 to 3 |
| In progress: Approve once and Deny, in the window and in notifications, from every saved gateway; questions (one page each, with Something else…, Back, Next, Send and Skip) in the composer's place; sudo, key, password manager, save-login and one-time-code prompts with masked fields; all of them kept through a reconnect and cleared when answered elsewhere | Approvals (Run, Reject, More, Approve once, Deny), folder and website approvals, questions, password prompts, approval modes | `1x-questions`, parity ledger | In the chat and in Omarchy notifications. Questions replace the composer, as in HQ. Password prompts use a masked field. | 2 |
| In progress: approvals, questions and prompts (needs you), a finished reply and a failed turn while you aren't looking at the window, each replaced by the next and cleared once answered or seen. Background done and the gateway's own notification.show are next | Notifications: reply ready, needs you, failed, background done, with scoped clearing | README, parity ledger (`notification.show` and `notification.clear`) | Omarchy notifications with action buttons, sent even with the window closed. | 2 |
| In progress: Send While Replying (Auto, Steer, Queue, Ctrl+Enter for the other), queued messages edited, sent now, sent in a thread and kept across a restart; no slash command menu yet | Composer queue, steer, edit before sending, Send While Replying (Auto, Steer, Queue), slash commands | `3x-composer`, parity ledger | Same modes and rules. Ctrl+Enter queues, as in HQ's Windows app. | 3 |
| In progress: Copy, Edit, Rewind to here, Regenerate, Branch, Reply in thread, React with chips, Read Aloud in the gateway's voice, Find (Ctrl+F) | Message actions: edit, regenerate, rewind, branch, react, reply, read aloud, find in chat | `1x-menus`, README | A menu on each message, plus keyboard shortcuts. | 3 |
| In progress: the model in the header, switching it with favourites, Reasoning and Fast; no Usage and Limits or Model Prices yet | Model menu: favourites, reasoning and fast modes, Usage and Limits, Model Prices | `1x-menus`, parity ledger | A model picker and a usage sheet. | 3 |
| In progress: photos and files by the + menu, drag and drop and paste, uploaded with the message, opened from the chat; no folders or links yet | Attachments: photos, files, folders, links, drag and drop, generated images | `1x-attachments` | Drag and drop into the window, and the desktop's file picker through the portal. Generated images draw in the chat. | 3 |
| In progress: Reply in thread and Send in a thread, a card under the message that folds when the chat moves on, opened as its own chat, kept across a restart; to check locally (O15) | Threads in a bot's chat | `3x-threads` | Same: a second session of the bot, drawn in place in the bot's chat. | 3 |
| In progress: rooms Hermes runs on the gateway, listed, opened, run, stopped, renamed and deleted; New group chat; approvals, Continue and Group info; to check locally (O16). Rooms an older desktop ran itself are not shown, as Hermes Desktop no longer runs them | Group chats, hosted rooms | `3x-groups`, parity ledger | Same, from the gateway's group calls. | 3 |

### Lists, pages and settings

| Status | HQ feature | HQ source | Lookout on Omarchy | Phase |
|---|---|---|---|---|
| In progress: HQ's switch at the top of the sidebar, Chats (bots, group chats and every chat) or Projects (each project with its chat count, then Home, the chats in none); a project is a folder any bot works in, so its page lists every bot's chats there, and New chat ▾ starts one in its folder with whichever bot you pick; Move to project on each chat, asked first; New project with a name and a folder (made under ~/Projects when left empty), from the + or from Move to project, which then moves the chat. All of it is kept on the gateway: a chat's folder says its project, and its bot is the one it started with. To check locally (O20). No Group By Project, project settings, default bot, pins or sort per project yet. **Must have for 1.0** | Projects: see them, open one, start a chat in it with any bot, move a chat into one, New Project | `3x-sessions` §3.4, §4.4, §8, [chats-switch], [bot-home] | A Chats and Projects switch in the sidebar, Move to Project on each chat, New Project with a name and folder. | 3 |
| In progress: pinned tiles, sections, hidden bots, pin and hide from a bot's menu; to check locally (O14) | Bots list: pinned tiles, sections, hidden bots | `02-bots-sessions`, `3x-botslist` | Same, in a sidebar. | 3 |
| In progress: HQ's Shapes heads with their colours, forms and looks, breathing while a bot replies; other themes draw the default head; no photos or moods yet | Bot heads: dot-matrix moods, shapes, robots, pixels, emoji, photos | `02-bots-sessions`, `3x-photoheads` | Heads drawn in QML, with the same moods. | 3 |
| In progress: your chats by date, search of the list and of what was said, pin, rename, unread, archive, delete, branch; no bot chips, projects or imported sessions yet; to check locally (O13) | Sessions: by date, bot chips, projects, full-text search, archive, chats from Telegram, Discord and Slack, imported Claude Code and Codex sessions | `3x-sessions`, README | Full-text search over the local cache, plus the gateway's own lists. | 3 |
| In progress: the Jobs page, with every bot's jobs in HQ's sections, search, a job's detail and run history, Run Now (asked first, a paused job kept paused), Pause, Resume and Delete; New Job and Edit Job with HQ's schedule choices, where results go and the model; to check locally (O17). No blueprints or Cron Inbox yet | Jobs (cron), job editor, Cron Inbox | `1x-pages`, `3x-jobs`, parity ledger | A Jobs page with run now, pause, edit and new. | 4 |
| In progress: the Kanban board, shown when the gateway has the plugin, with its boards, the status chips in HQ's order, task rows with heads and HQ's meta words, search, Move To, Assign To, Archive with Undo, Delete (asked first) and New Task; a task's sheet with its status, the next step, Assigned To, Priority, what it waits on, its description (editable), result, latest update and last error, and its comments (with Post and Start Over), activity and runs; every write shows at once and is put back on its own task if refused; to check locally (O18). Rename Board and Delete Board (not the default one, asked first). The board's problem notes with their actions, and the worker's log. No attachments or estimate yet. Tasks and Goals not started | Kanban, Tasks, Goals | `1x-pages`, `docs/goals.md` | Pages for each. Tasks and Goals need HQ's push add-on on the gateway. | 4 |
| In progress: the Artifacts page, collected as HQ collects them from each bot's 50 most recent chats (a chat is read again only when it changed), with All, Images, Files and Links, a picture grid with previews, files and links by day, and Show in Chat and Copy Path or Link; a link opens in the browser, a text file in a viewer (Markdown as Preview or Source), any other file in its app; search by name, path or chat; files the gateway can't find folded behind Unavailable (N) until Refresh; Remove, asked first and kept per gateway; what was found kept per gateway between launches, so only changed chats are read again; to check locally (O19). No picture viewer paging, pictures from other sites, Share or Tiles yet | Artifacts and live Tiles | `1x-pages`, README | An Artifacts page and pinned Tiles. | 4 |
| In progress: one page per bot with Skills (most used first), Tools (with Needs keys), Connectors (with their status in words) and Plugins (with servers not connected and Update available), each with its switch, shown at once, written one at a time per bot and put back with the gateway's reason if refused; search; to check locally (O21). No skill pages or installs, tool setup, adding or signing in to connectors, plugin install, update or settings, or Connect Apps yet | Capabilities: Skills, Tools, MCP connectors, Plugins, Connect Apps | `3x-capabilities`, `1x-settings` | Same pages and actions. | 4 |
| In progress: a Settings page (Ctrl+,) with the gateway in use (state, bot count, Hermes version, address), the saved gateways to switch between, each bot with Edit Bot (title and description, sent as one change), New Bot (name checked as you type, cloned from the default with its sign-ins and skills, its SOUL.md written, then opened and asked to introduce itself when a model is ready), Capabilities, About, and Diagnostics (the app, the gateway with its recent reconnects, startup times, recent errors folded and kept across launches, and Copy Diagnostics with passwords, tokens, cookies and web-address details taken out); to check locally (O22, O23). No profiles' models, providers and sign-ins, delegation routing, vault, config issues, search, or deleting a bot yet | Settings, gateways, bot editing, New Bot, profiles, providers and sign-ins, delegation routing, vault, config issues | `1x-settings`, `3x-settings`, parity ledger | A Settings area with the same sections, plus search. | 4 |
| Not started | More pages: Usage charts, Spawn Tree, Star Map, webhooks, Status and Maintenance (logs, restart, Update Hermes), messaging setup | `3x-morepages`, README | A More area with the same pages. | 4 |
| In progress: offline screen with the reason, a countdown on HQ's retry ladder, Try Again and Switch to; lists come later | Offline screen and reconnect | `3x-offline` | Lists draw from the local cache. A clear reason and next step when a gateway can't be reached. | 1 |
| In progress: the Diagnostics page under Settings, with Copy Diagnostics and recent errors kept across launches (see the Settings row); to check locally (O23). No performance log, crash and hang counts, or `lookout doctor` yet | Diagnostics and performance logs | `3x-diagnostics` | A Diagnostics page and `lookout doctor`. | 4 |

### The bot's computer

| Status | HQ feature | HQ source | Lookout on Omarchy | Phase |
|---|---|---|---|---|
| Not started | Files, Changes (diffs) and session worktrees | README, parity ledger | A file browser and a diff view. | 5 |
| Not started | Terminal with tabs and copy and paste | `docs/spec/terminal.md` | A terminal pane in the window. | 5 |
| Not started | Shared browser: watch a bot's browser and take control | README, `docs/browser-workspace.md` | A live view in a pane. Needs HQ's browser add-on on the gateway. | 5 |
| Not started | Browser beside a chat, for previews of local dev servers | `docs/browser-workspace.md` | Previews open as Chrome app windows beside Lookout. | 5 |
| Not started | Bot Screen: watch and control the whole computer | `3x-screen` | A native VNC client in a pane, built from HQ's own spec for one. | 5 |
| Not started | Presence: a bot's browser and screen use | `3x-presence` | A presence line in the chat and in the bar. | 5 |

### Voice

| Status | HQ feature | HQ source | Lookout on Omarchy | Phase |
|---|---|---|---|---|
| Not started | Voice memos: hold to record, cancel, lock | `1x-voice` | Recorded with Qt Multimedia. | 6 |
| Not started | Talk, Read Aloud, dictation | `3x-talk` | Talk in the window. Speech in and out through the gateway's voice services or local models. | 6 |
| Not started | Live Words | `3x-live-words` | Words as you speak, through a local speech model or the gateway. | 6 |
| Not started | GPT-Live and Grok Live engines | `3x-gpt-live`, `3x-grok-live` | GPT-Live: audio goes from Lookout to OpenAI over WebRTC, and the key stays on the gateway, as in HQ's spec. Grok Live needs HQ's push add-on. **[Check]** HQ's spec says GPT-Live is built on a branch, not yet merged. | 6 |

### Everything else

| Status | HQ feature | HQ source | Lookout on Omarchy | Phase |
|---|---|---|---|---|
| Not started | Shopping cards, product page, Notify Me | `3x-shopping` | Same cards and pages. | 7 |
| Not started | Phone Calls (beta) | `docs/phone-calls.md` | Same review step before anything dials. | 7 |
| Not started | Travel, Briefs, Drafts, Insights, Coding, Open Quickly, Type to Chat | `App/` and `windows/src/HermesHQ.Windows/Features/` | Same areas. Open Quickly is Ctrl+K. | 7 |
| In progress: follows the Omarchy theme live (from the template) | Looks: skins, Desktop Look, compact density, UI Scale, backgrounds | `3x-desktoplook`, README | Omarchy's theme, always. Density and scale follow Omarchy's text size setting. HQ's skins don't carry over, since Omarchy themes do that job. | 1 |
| In progress: keyboard path to chat and approvals | Accessibility | `3x-a11y` | Accessible names on every control and a keyboard path to everything, checked each phase. | All |
| Not started | Pins, list orders and settings that follow you between devices | README | Same, through the gateway. | 4 |

## Omarchy acceptance checks

Lookout is only done when it passes these on Omarchy. [docs/local-checks.md](docs/local-checks.md) says how to run the ones that need a real desktop.

| Check | What it means | Phase 0 |
|---|---|---|
| O1 Native window | Opens from the launcher and the keybind; `hyprctl clients` shows `xwayland: 0`; up in well under half a second | To check locally |
| O2 Input and clipboard | Typing, Omarchy's shortcuts, copy and paste in and out | To check locally |
| O3 Notification approvals | Approve once and Deny in an Omarchy notification reach the gateway, window open or closed | First pass, to check locally |
| O4 Keyring | Gateway passwords in gnome-keyring; nothing secret in `~/.config/lookout` or `~/.local/share/lookout` | Tested in CI against a real gnome-keyring; check locally |
| O5 No listener | Nothing from Lookout in `ss -ltnp`; control socket 0600; service survives reboot and `kill -9` | Socket mode tested in CI |
| O6 Theme and language | Theme and language changes apply live, light and right-to-left included | From the template; Phase 1 |
| O7 Bar | An Omarchy shell bar widget with the waiting count and whether every gateway is reached; clicking opens Lookout | Widget written and its state file tested in CI; `lookout setup` puts it on the bar; to check locally with `omarchy agent look plugin` |
| O8 Install and remove | Package, `lookout setup` and `teardown` | PKGBUILD built, checked with namcap, installed and removed in CI; setup and teardown tested; to check locally |
