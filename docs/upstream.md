# Keeping up with HQ

Lookout rebuilds the original native HQ app from [hermes-hq-app](https://github.com/mrcharlesiv/hermes-hq-app). This page records which upstream revision the port follows, so a later change upstream can be found and carried over.

## What Lookout follows

| Source | Revision | Date | Notes |
|---|---|---|---|
| Native HQ (repository root: `docs/spec`, `HermesKit`, `App`, `windows`) | `83273eb88c52e84c0de11e681126796bf1a56a96` | Dec 14, 2026 | The specs and code every Lookout page is ported from. |
| Upstream head, last checked | `78b7812c` | Dec 31, 2026 | 93 commits since `a72a807`. Native HQ changed once (Dec 26, public PR #1489): projects known by their id with the gateway's own member lists, which Lookout follows; its unread and working changes don't apply, since Lookout takes both from the gateway as they are. The original Windows app gained a status bar, a self-improvement page, synced job briefs, hold to speak in Talk, tasks in their own chats and places pinned to the top bar (Dec 29); they're weighed as Phase 7 reaches them. Everything else is HQ 2 or the repository's own checks. |
| Hermes gateway contract (as vendored in `v2/vendor/hermes`) | Hermes Agent `0d1146454c1f98757ec420f14ab480c29dc8367e` | | Every JSON-RPC method Lookout calls is in it. |

## HQ 2

Upstream added HQ 2 ("HQ Bot" 0.5.0, a migration preview) on Dec 18 and 19, 2026, beside the native app. It is an Electron and TypeScript desktop app for the Mac, with native iPhone and iPad builds, and it talks to both Hermes and OpenClaw. Its README asks people to keep the native HQ clients installed while it is tested, and its Mac bundle opens the native HQ as a second window, HQ Workspace.

What HQ 2 has that native HQ doesn't:

- GBrain pages, search and saved facts (needs the HQ GBrain plugin on the gateway).
- Marketplace: Connect Apps (built-in connectors or Composio), Skills & Plugins, and per-bot MCP servers.
- OpenClaw gateways beside Hermes.
- A prompt library in the composer, and recovery of unconfirmed messages.
- A Files browser with a folder's staged and working Git changes.
- Backup and import of layout, appearance and pins.
- Bot Info with the default model and reasoning effort, and a face editor with themes.
- Live tool calls shown as one line, rows, bubbles, at the bottom or in the header; window tabs.

Decided Dec 19, 2026: Lookout follows native HQ through Phase 7, then takes the HQ 2 features that suit it, chosen one by one rather than porting HQ 2 whole. HQ 2's list is kept here for that choice.

## Checking for changes

```bash
scripts/check-upstream.sh ~/src/hermes-hq-app
```

It fetches upstream and lists the commits since the native revision above, split into native HQ and `v2/`. When native HQ moves, port what changed and update the table.
