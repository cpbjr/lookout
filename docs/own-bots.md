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
- **Only this computer.** It listens on 127.0.0.1, on a port it picks, and takes a token from
  `~/.local/share/lookout/host/token` (0600). The port and token never leave the computer; a phone or another computer
  can't reach it.
- **Data** lives in `~/.local/share/lookout/host/`: `host.db` (SQLite through Qt SQL, WAL, 0600, `user_version`
  migrated once per step, an older file copied first). API keys are never in the database: for now they are in
  `keys.json` (0600) beside it, by Bot, and they move to the keyring with the setup sheet.
- **Folders:** each Bot works in `~/Lookout/Bots/<bot>` unless you pick another.

## What a Bot can do

As in HQ 2: read and write files in its folder, run commands, search the web and fetch pages. Each step that changes
something, runs a command or leaves the folder asks first, with Lookout's own approval card; Allow for this chat covers
the same command in the same folder, never a program. Full access (no asking) is a per-Bot choice made in Lookout's
Bot settings, never from a message. Requests expire after 30 minutes, and silence is never a yes.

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
  25 steps. Stop ends a waiting card as a no. `ownBotsUseToolsAndAsk` covers it.
- Next: the systemd unit beside Lookout's, so jobs run with Lookout closed; then step 3.

## Order of work

1. **The host and plain chat** with an API key: Anthropic, OpenAI, OpenRouter, or any OpenAI-compatible address,
   which covers Ollama on this computer. Streamed replies, Stop, history, several Bots, chats listed and renamed.
   Setup in Lookout: Run Bots on this computer, pick a model, paste a key or point at Ollama.
2. **Tools with approvals:** files in the Bot's folder, commands, web search and fetch.
3. **Codex and Claude Code** on this computer as Bots, through their own app-server and CLI, signed in as you already
   are there.
4. **Jobs** (schedules), notes and skills, projects, and editing or going back in a chat.

Each step is its own piece on main, with tests against a fake model server, as the rest of Lookout is tested.
