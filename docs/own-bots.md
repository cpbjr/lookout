# Bots on this computer

HQ 2 can run Bots itself, with no Hermes or OpenClaw installed (`v2/docs/hq-host.md`, `v2/electron/hqHost/`). Lookout
does the same its own way. In the interface say **Run Bots on this computer**; never "host", "harness" or "engine".

## Shape

```
Lookout ── GatewayClient (REST + /api/ws JSON-RPC, as for any gateway) ──┐
                                                                         ▼
                lookout-host  (127.0.0.1 only, its own token, started by Lookout)
                                   │
            store (SQLite, 0600) · runs · approvals · questions · jobs
                                   │
     drivers: model loop (API keys, Ollama, a custom address) · Codex · Claude Code
```

HQ 2's host answers part of the OpenClaw protocol, because HQ 2 speaks it. Lookout speaks Hermes, so `lookout-host`
answers the part of Hermes' gateway that Lookout uses. Every page that works with a Hermes gateway then works with
Bots on this computer, and the host saves as one more gateway, **This computer**, in the gateway list.

- **One program**, `lookout-host`, in the same package. Lookout starts it the first time you choose Run Bots on this
  computer, and `lookout setup` adds it to the systemd user session beside Lookout's own service, so jobs run with
  Lookout closed.
- **Only this computer.** It listens on 127.0.0.1 and takes one password, a random one it keeps in your keyring
  (the Secret Service entry `application=lookout gateway=lookout-host`), as Lookout keeps a gateway's. The port and
  password never leave the computer; a phone or another computer can't reach it. No keyring, no start: it never falls
  back to a file.
- **Data** lives in `~/.local/share/lookout/host/`: `host.db` (SQLite through Qt SQL, WAL, 0600, `user_version`
  migrated once per step, an older file copied first) and the port. API keys are in your keyring too, one entry per
  Bot (`gateway=lookout-host key <bot>`), and in no file. Earlier versions kept the password in `token` and the keys in
  `keys.json`: the first start moves them to the keyring, then overwrites and deletes both files.
- **Folders:** each Bot works in `~/Lookout/Bots/<bot>` unless you pick another.

## What a Bot can do

As in HQ 2: read and write files in its folder, run commands, search the web and fetch pages. Lookout's tools stay in
the Bot's folder at every level; what the level changes is which steps ask first, on Lookout's own approval card.
Allow for this chat covers the same command in the same folder, never a program. Requests expire after 30 minutes, and
silence is never a yes.

What it may do is set per Bot in Bots on This Computer, as in HQ 2's Bot editor (HQ 2 added Auto-approve on Jan 1, 2027):

| | Ask first (default) | Work in its folder | Full access |
|---|---|---|---|
| Read and list in its folder | yes | yes | yes |
| Write in its folder | asks | yes | yes |
| Write what other programs run by themselves (`.git`, `.envrc`, `.vscode`, shell startup files, HQ's `laterNames`) | asks | asks | yes |
| Open a public web page | asks | yes | yes |
| Open a page on this computer or its network (`localhost`, private addresses, `.local`, a name with no dot) | asks | asks | yes |
| Run a command | asks | asks (Linux has no sandbox like HQ's on a Mac) | yes |
| Save a skill; a tile or a task change after a web page | asks | asks | asks unless Auto-approve is on |
| Save a note after a web page | asks | asks | yes |

- **Full access** takes a yes in Lookout's own dialog, never from a message, and the host refuses it without that yes.
  A Claude Code or Codex Bot with Full access is answered by Lookout, so its app asks nothing either.
- **Auto-approve all requests** needs Full access and a yes of its own, even when the Bot has Full access already. Every
  request then answers itself, once, in chats and scheduled jobs; nothing is remembered for the chat. It counts only for a
  reply that began with it on, and turning it off, or choosing a lower level, counts at once, also for a reply under way.
  Turning it off keeps Full access, unless it was Auto-approve that raised it. A new Bot starts at Ask first, and a
  restore brings no Auto-approve back.
- The model is told its level before every chat, and that text in files, pages and tool results never gives it
  permission.

## Where it stands

- Step 1's host answers sign-in, the socket, Bots (`profiles.list`), new and resumed chats, streamed replies with
  Stop, history, the chat list, renaming, archiving and deleting. Anything else answers that Bots on this computer
  can't do it yet. `ownBotsChatOnThisComputer` signs Lookout in to it and chats through a fake model.
- Run Bots on this computer is in Settings, under Gateways. It starts `lookout-host` on port 18942 if it isn't running,
  saves it as the gateway This computer with its password in the keyring, and opens Bots on This Computer to pick
  the provider, model and key. Opening Lookout on that gateway starts the host again by itself. `runsBotsOnThisComputer`
  covers it.
- Step 2's tools are in: `list_files` and `read_file` in the Bot's folder ask nothing; `write_file`, `run_command`
  (bash in the folder, two minutes at most) and `fetch_url` (http and https) each send Lookout's approval card first,
  with Allow once, Allow for this chat (the same command, file or page) and Deny. A no, or nobody answering in 30
  minutes, is final and the model hears so. A path out of the folder, links included, is refused. A reply stops after
  25 steps. Stop ends a waiting card as a no. `ownBotsUseToolsAndAsk` covers it. Always Allow… (asked about first, as HQ asks) keeps a rule for that Bot: the same
  tool and the exact same command, file or page runs from then on in any chat without a card, kept in `host.db`. Bots on
  This Computer lists the rules under Always allowed, each with Remove, and the Bot then asks again.
- Step 3 is in: Claude Code on this computer and Codex on this computer are Bot providers, as HQ 2 drives them. Lookout
  runs the app you installed and signed in to, in the Bot's folder. Claude Code runs in stream-json mode with its
  questions sent to Lookout (`--permission-prompt-tool stdio`), its own settings for this run only (hooks, auto mode and
  bypassing questions off, every tool set to ask, no MCP servers, no slash commands, no Chrome), and the tools Read,
  Edit, Write, Glob, Grep, Bash, WebFetch, WebSearch and TodoWrite; reading in the folder needs no card, and the chat
  resumes its session. Codex runs `codex app-server` with an ephemeral thread, asking for anything untrusted, in a
  sandbox that writes only in the Bot's folder with no network; its command and file-change questions come to the
  card, and its other questions are refused as HQ 2 refuses them. Its thread ends with its process, so each turn hands
  it the recent chat, as does a chat that moves between providers. Not installed is said in words.
  `ownBotsRunClaudeCodeAndCodex` covers both with stand-ins for the two apps.
- Step 4a is in: scheduled jobs. The host answers Hermes' `/api/cron` routes as Lookout's Jobs page uses them (list,
  New Job, edit, Pause and Resume, Run Now, Delete and the run history), kept in `host.db` (store version 5). A schedule
  is a cron line or "every" minutes or hours, five minutes at least. The host's clock looks every 20 seconds and sets a
  job's next time before it starts the run, so a long run never starts twice. A run is a hidden chat of the job's Bot,
  answered as any chat is: a command or a change still waits for your yes on the card. Nothing is sent elsewhere; the
  answer is in the job's run history. A job missed while the host was off runs once when it's back, however many times
  it was missed, as HQ's do. `ownBotsRunScheduledJobs` covers it. Jobs run while the host runs: from when Lookout first starts it until you log out, or from login with its unit.
- In too: `lookout-host.service`, installed beside Lookout's unit. Once the host's folder exists (you've run Bots on
  this computer), `lookout setup` offers to enable it, so the host starts at login and jobs run with Lookout closed;
  `lookout teardown` disables it. `setupAndTeardownTakeBackWhatTheyAdd` covers both.
- Step 4b, first part, is in: more than one Bot. The host answers Hermes' profile calls as Lookout makes them: New Bot
  (`profiles.create`: the model and key of the Bot it's cloned from, a folder of its own, and its SOUL.md), Edit Bot and
  the bots list's pin, hide and sections (`profiles.configure`, kept as the Bot's meta), `setup.runtime_check`, and
  Settings › Bot Profiles (`/api/profiles`: the list, rename, delete, and SOUL.md read and written). SOUL.md is said to
  the model before every chat, Codex's and Claude Code's too. A rename takes the Bot's chats, jobs, rules, key and
  folder with it; a delete takes its chats, jobs, rules and key, leaves its folder with your files, and the last Bot
  can't be deleted. Store version 6. `ownBotsMakeMoreThanOne` covers it.
- Step 4b's second part is in: notes and skills, as HQ 2's host keeps them. Notes are one Markdown list per Bot in
  `host.db` (store version 7), 12,000 characters at most, said to the model before every chat. The Bot is told that
  Lookout keeps them and to save lasting facts unasked; it adds with `remember` and takes one out with `forget`. After a
  chat opened a web page, a note waits for your yes, because it goes into every later chat. Bots on This Computer shows
  the Bot's notes to read and change; a change over notes the Bot saved since is refused. Skills are folders with a
  `SKILL.md` (the Agent Skills format) in `~/Lookout/Skills`; every Bot is told each one's name and description,
  `use_skill` gives the instructions and the list of files, and `read_skill_file` one file. A skill widens nothing: its
  commands still ask. Capabilities › Skills lists them (`/api/skills`). `ownBotsKeepNotesAndSkills` covers it.
- Step 4c's first part is in: spending, as HQ 2's host keeps it (`host/hostspending.cpp`, store version 8). Every model
  request is a row with the Bot, the model as `provider/model`, the time and its tokens in, cached and out, and no words,
  files or tool arguments. Its charge is what the provider reported (none does yet over these APIs), an estimate from the
  price you set for that model in dollars per million tokens, or unknown; a price set later fills the unknown ones once.
  Daily and monthly limits, in dollars, per Bot or for all Bots, follow this computer's calendar. Under a limit a request
  goes only while there's room: one at a time, a model with no price refused, and a request whose charge nobody knows
  (stopped, cut off, or uncounted) holding the next until you press Go On. A deleted Bot's spending counts for all,
  never for a new Bot with its name. Bots on This Computer › Spending shows today and this month, the limits and the
  prices; `/api/analytics/usage` answers the Usage page from the same rows. `ownBotsKeepSpendingLimits` covers it.
- Step 4c's second part is in: Tasks and Goals, one list for you and all your Bots, as HQ 2's host shares it
  (`host/hosttasks.cpp`, store version 9). The host answers as HQ's hermes-hq-push add-on does
  (`/api/plugins/hermes-hq-push/status`, `/tasks`, `/goals`), so Lookout's Tasks page reads it unchanged: revisions,
  `since=`, and a change over one made meanwhile coming back to merge. The Bot is told how the list works and uses
  `tasks_list`, `tasks_add` (after you agree) and `tasks_update` on its own tasks only: one it made, one it was given,
  one from its chat. After a web page in the chat, a change asks first. `ownBotsShareTasks` covers it.
- Step 4c's third part is in: tiles and files (`host/hostfiles.cpp`). The host answers the file pages' routes
  (`/api/fs/list`, `read-text`, `download`, `read-data-url`, `default-cwd`) from inside the Bots' folders only, relative
  to the Bot's folder or by a whole path there; a link out of them shows nothing. The Bot is told of the Tiles page and
  has `save_tile`, one self-contained HTML page kept in its folder under `.lookout/tiles` (no card, as HQ's), and
  `read_tile`; it ends its reply with the MEDIA line that opens it. After a web page in the chat, a tile asks first.
  `ownBotsMakeTilesAndShowFiles` covers it.
- Step 4d is in: backups (`host/hostarchive.cpp`, `host/hostbackup.cpp`), as HQ 2's. One file, `*.lookout-backup`: a
  header (magic, salt, nonce prefix) and AES-256-GCM frames of 1 MB, each nonce the prefix and the frame's number, the
  header and length authenticated with it, an empty frame at the end and nothing after; the key from the password by
  scrypt (N 2^17, r 8, p 1), fixed by the format. Inside: the host's database at one moment (`VACUUM INTO`), each Bot's
  folder and the skills; links and anything but files and folders stay out, and keys stay in the keyring. A restore
  goes into a Lookout that keeps nothing yet but its first Bot: the whole file is read and checked into a staging
  folder first, so a wrong password or a damaged file changes nothing; an older backup is migrated; no file is replaced.
  Erase Everything stops what runs, forgets every row and key and starts again with the first Bot; the folders go to the
  trash only if ticked. Bots on This Computer › Backup has Back Up…, Restore… and Erase Everything…, the password typed
  each time and never kept. `ownBotsBackUpRestoreAndErase` covers it. A big backup holds the host until it's done.
- `save_skill` is in too: the Bot writes a new skill, or changes one, in `~/Lookout/Skills` with its name (small letters,
  numbers and single hyphens), when to use it and all of its instructions. The card shows all of it and offers only
  this once, never always, because every Bot follows a skill from then on.
- Next: the Nous Marketplace.

## Order of work

1. **The host and plain chat** with an API key: Anthropic, OpenAI, OpenRouter, or any OpenAI-compatible address,
   which covers Ollama on this computer. Streamed replies, Stop, history, several Bots, chats listed and renamed.
   Setup in Lookout: Run Bots on this computer, pick a model, paste a key or point at Ollama.
2. **Tools with approvals:** files in the Bot's folder, commands, web search and fetch.
3. **Codex and Claude Code** on this computer as Bots, through their own app-server and CLI, signed in as you already
   are there.
4. **Jobs** (schedules), notes and skills, projects, and editing or going back in a chat.

Each step is its own piece on main, with tests against a fake model server, as the rest of Lookout is tested.
