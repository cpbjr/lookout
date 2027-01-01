#!/usr/bin/env python3
"""A loopback stand-in for a Hermes gateway with one bot, one chat and one kind of approval, for Lookout's tests.

It reuses fake-gateway.py (copied from Hermes HQ) for sign-in and the socket ticket, and replaces its WebSocket loop
with one that speaks the parts of Hermes' JSON-RPC that Lookout's first phase uses. The shapes follow HQ's fixtures
(build47-fixture-gateway.py and questions-gateway.py) and HQ's specs 04 and 1x-questions. Invented data only; it never
talks to anything but the client on 127.0.0.1.

  event gateway.ready                     sent when the socket opens
  client.capabilities {server_requests}  remembered per socket
  profiles.list                          one bot, "Hermes", with one chat
  prompt.submit {session_id,text,profile,submission_id}
      a missing submission_id is refused as invalid_params, as a canonical owner refuses it; otherwise
      streams message.start, message.delta x3, message.complete
      a text containing "approve" first sends an `approval` server request for `rm -rf build/`,
      waits for the answer (a result {"choice": ...} or approval.respond), then replies with what was chosen;
      "approve later" waits 10 seconds before asking, so there's time to close the window first
  approval.pending / approval.respond    the queue behind the server request
  Questions and prompts (HQ's spec 1x-questions), each a server request the turn waits on:
      "ask me" sends a clarify with three questions (pick one, pick any, open); "sudo", "secret", "unlock",
      "save login" and "verify code" send sudo, secret, vault.unlock_prompt, vault.save_login and vault.code.
      The reply says what came back. clarify.lock {request_id, question_id, answer, profile} locks one answer, and
      the lock that empties `remaining` settles it; a response frame settles the rest ({} skips a clarify).
  session.resume and session.events.since list what still waits as open_requests (resume: only when any)
  "read the terminal" and "set me up" send terminal.read and setup_choose, and the state keeps the errors they get
  "use tools" thinks, says a word, runs two commands and reads a file, edits one with a diff, updates its to-do list,
      then replies; the stored rows hold the same turn: reasoning, tool_calls, the tool rows, the reply
  GET/PUT/DELETE /api/env, GET /api/providers/oauth, DELETE /api/providers/oauth/<id>,
  GET /api/providers/custom-endpoints, DELETE /api/providers/custom-endpoints/<id>
                                         Settings › Providers: an Anthropic key, a signed-in subscription and one
                                         endpoint of your own
  GET /api/hermes/update/check, POST /api/hermes/update/channel {"channel"}, POST /api/hermes/update
                                         the Update Hermes sheet; POST /__fixture/update {"can_apply", "method",
                                         "selectable", "channel", "bump"} changes how Hermes is installed here
  GET /api/profiles, GET/PUT /api/profiles/<name>/soul, PATCH/DELETE /api/profiles/<name>
                                         Bot Profiles, with each SOUL.md kept here; POST /__fixture/soul-edit
                                         {"profile", "content"} changes one elsewhere, /__fixture/profiles {"soul": true}
                                         refuses saves
  GET /api/config                        the display section: show_reasoning (POST /__fixture/display changes it)
  "slow reply" streams a long reply over about 4 seconds, for sends while a reply runs (HQ's spec 3x-composer)
  session.redirect {session_id,text,profile} puts words into the running turn: "redirected" (the reply goes on
      with "Noted: <text>." and its message.complete repeats the whole turn), or as POST /__fixture/redirect
      {"redirect": "queued"|"rejected"|"live"|"4010", "steer": "queued"|"4010"} says: "queued" runs it as the next
      turn, "rejected" answers delivered:false, "live" answers rejected by a live agent (so session.steer is
      tried, which answers as "steer" says), "4010" can't redirect at all; with no turn running it's rejected
  POST /api/audio/speak?profile= {text}  {ok, mime_type, data_url}: a "clip" that is just "clip:<text>\n", for Read
      Aloud; POST /__fixture/speak {"fail": "words"} makes it answer {ok: false, detail: words} instead
  prompt.submit's api_text (what only the model sees) is kept in the state with the prompt, and the answer's
      user_row_id is the stored row's id
  session.resume's info and session.info carry the chat's model, provider, reasoning_effort and fast
  model.options {profile, session_id, explicit_only, refresh}  two providers, as HQ's menus fixture has them
  session.mutate {session_id, request_id, expected_revision, expected_generation, operation, payload}
      a canonical model pick, fenced at the chat's revision (revision_conflict otherwise) and carrying its own
      request id: payload {model, provider, [confirm]}; deferred while a turn runs; an Opus answers
      confirmation_required with a confirm token nothing but that token in payload.confirm applies; one the
      provider doesn't list answers status refused, model_resolution_failed; emits session.info
  config.set {key, value, session_id, profile, confirm_expensive_model}
      model "<id> --provider <slug>" switches (deferred while a turn runs), and an Opus asks for confirm_expensive_model
      first; one the provider doesn't list fails with 5001; reasoning takes a level; fast "fast"|"normal" only on a
      model that can; each emits session.info with the chat's new state
  message.react {emoji, author, row_id | newest_role} sets or (emoji null) takes off that author's reaction on the
      row, and answers {row_id, reactions}; a stored row's reactions come back with it in the history
  prompt.submit {truncate_before_row_id, confirm_truncate, confirm_empty_truncate, rebind_survivor_row_ids}
      a rewind, an edit or Regenerate: the stored rows from that one on go first (confirm_truncate is required,
      and an unknown row is refused), and survivor_row_id_map says what each listed row is now (null: gone)
  "fail please" starts a reply and ends it with an error frame; "reply later" replies after 5 seconds, and "fail please later" fails after 5
  POST /__fixture/settle                 settles the oldest open question or prompt as another client would: no event
  POST /__fixture/cancel                 withdraws it, with request.cancel
  session.interrupt {session_id,profile}
      stops the turn in flight: after a moment to unwind (0.3 s, or 1.5 s when the prompt says "slow stop") it ends
      with message.complete {text: <the part sent so far>, status: "interrupted"}, as the real gateway ends a stopped
      turn, and the call answers {"status": "interrupted"}
  Turns run one at a time, and each ends with session.info {running: false}, as on the real gateway. A prompt that
  arrives while a turn runs waits for it; the state records that it came mid-turn, and whether it was queued.
  GET /api/sessions/<stored id>/messages?profile=&limit=&offset=&order=latest|oldest
      the chat's stored rows (one per message sent, one per reply that said something), on the signed-in session,
      as HQ's core route answers it; --history FILE starts the chat with the rows in FILE
  POST /__fixture/mode {"status": N, "body": "...", "retry_after": S}
      the sign-in and the socket ticket answer that status (and Retry-After) until {} turns it off, to stand in
      for a gateway that is down, busy, turning the address away or not Hermes at all
  --nous: Sign in with Nous too, as HQ's spec 01, §6-7 describes, with the fake standing in for Portal:
  GET /api/status                        auth_providers ["basic","nous"], auth_flows ["cookie","native_pkce"]
  GET /auth/native/authorize?provider=nous&code_challenge=&code_challenge_method=S256&redirect_uri=&state=
      checks the request as Hermes does, then sends the browser straight to redirect_uri?code=&state= (Portal
      signs in at once); POST /__fixture/nous {"deny": true} makes it send error=access_denied instead
  POST /auth/native/token {code, code_verifier}      the PKCE exchange; a code works once
  POST /auth/native/refresh {refresh_token, provider} rotates both tokens; a spent refresh token revokes them all
  Authorization: Bearer <access>          accepted on REST and the socket ticket until --access-ttl runs out
  GET /__fixture/state                   with --nous, also its exchanges, refreshes, revocations and bearer reads
  GET /__fixture/state                   password posts, prompts, approval answers, interrupts (for the tests)
  inbox.list / inbox.read                Cron Inbox deliveries; POST /__fixture/inbox {"items", "unsupported", "list_fail",
                                         "read_fail_ids", "list_delay", "read_delay", "unread_count", "running", "finish"}

  python3 tests/fixtures/gateways/chat-gateway.py --port 9400 --credentials /tmp/lookout-fixture.json
  (run again with the same file, it keeps the account it made, so a saved gateway signs in as before)
"""
import argparse
import base64
import copy
import hashlib
import importlib.util
import json
import re
import os
import pathlib
import secrets
import socket
import struct
import sys
import threading
import time
import uuid
import zlib
from http.server import ThreadingHTTPServer
from urllib.parse import parse_qs, quote, unquote, urlsplit

_spec = importlib.util.spec_from_file_location('fake_gateway', pathlib.Path(__file__).with_name('fake-gateway.py'))
auth = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(auth)

SESSION = 'c0ffee01'
STORED = '20261217_120000_lookout01'
LOCK = threading.Lock()
STATE = {'prompts': [], 'answers': [], 'capabilities': 0, 'interrupts': [], 'history_reads': 0, 'refused_dials': 0,
         'asked': [], 'settled': [], 'locks': [], 'probes': 0, 'pending_params': [], 'errors': [], 'redirects': [],
         'steers': [], 'truncates': [], 'reactions': [], 'spoken': [], 'leases': [], 'config_puts': [], 'config_sets': [], 'mutates': [], 'model_options': [],
         'uploads': [], 'attached': [], 'detached': [], 'deleted': [], 'downloads': [], 'data_urls': [], 'oldest_reads': [], 'project_reads': [], 'project_creates': [], 'moves': [], 'mkdirs': [], 'cap_writes': [], 'reloads': 0, 'bot_creates': [], 'log_reads': [], 'usage_reads': [], 'doctors': 0, 'actions': [], 'delegation_params': [], 'catalog_params': [], 'completions': [], 'slash_execs': [], 'dispatches': [], 'webhook_writes': [], 'env_writes': [], 'delegation_writes': [], 'vault_calls': [], 'vault_secrets': [], 'config_issue_reads': [], 'auth_checks': [], 'update_channels': [], 'update_cancels': [], 'profile_writes': [], 'model_writes': [], 'model_catalog_reads': [], 'skill_hub': [], 'skill_content_reads': [], 'mcp_tests': [], 'mcp_removes': [], 'mcp_adds': [], 'oauth_starts': [], 'oauth_callbacks': [],
         'oauth_polls': [], 'oauth_cancels': [], 'messaging_writes': [], 'messaging_reads': [], 'messaging_tests': [], 'pairing_writes': [], 'graph_reads': [], 'node_reads': [], 'foreign': [], 'workspace': [], 'workspace_writes': 0,
         'created': [], 'resumes': [], 'sidebar_reads': 0, 'searches': [], 'session_edits': [],
         'branches': [], 'configures': [], 'thread_prompts': [], 'group_calls': [], 'cron_calls': [], 'triggers': [], 'kanban_calls': [], 'gbrain_calls': [],
         'process_reads': 0, 'process_params': [], 'compresses': [], 'side_tasks': [], 'inbox_calls': [],
         'toolset_config_reads': [], 'toolset_provider_writes': [], 'toolset_post_setups': [],
         'toolset_model_reads': [], 'toolset_model_writes': [], 'terminal_writes': [], 'env_reveals': [],
         'worktree_reads': [], 'presence_health_reads': 0, 'watch_calls': [], 'watch_acks': []}
QUEUE = {}       # request_id -> entry
ASKS = {}        # srq id -> Ask, the questions and prompts still waiting
DISPLAY = {'show_reasoning': True, 'tool_progress': 'all'}   # GET /api/config's display section
SOCKETS = []
MODE = {}        # set by /__fixture/mode: how the sign-in and ticket answer instead
NOUS = {'on': False, 'ttl': 300, 'deny': False, 'codes': {}, 'access': {}, 'refresh': {}, 'spent': set(),
        'exchanges': 0, 'refreshes': 0, 'revoked': 0, 'bearer_reads': 0, 'user': 'user_lookout'}
HISTORY = []     # the open chat's stored rows, as the gateway's database keeps them
PROCESSES = []   # the open chat's background processes, as process.list reports them (POST /__fixture/process)
COMPRESS = {'mode': 'ok'}   # POST /__fixture/compress: /compress answers old, error, pending, noop, aborted or ok
PRICES_MODE = {'mode': 'gateway'}   # POST /__fixture/prices: gateway (pricing in the catalog), fallback (none) or pending
USAGE = {'balances': False, 'plans': True, 'usageFail': False, 'billingFail': False, 'routerBalance': None, 'credits': False, 'noContext': False}   # POST /__fixture/usage
BOT_CHAT = STORED   # the bot's own chat: hidden from Sessions, named by profiles.list
# Every chat the gateway keeps, by stored id. One is open at a time (session.resume or session.create switches),
# and HISTORY, SESSION and STORED are that one's. Seeded by POST /__fixture/chats.
CHATS = {STORED: {'runtime': SESSION, 'profile': 'default', 'title': 'Bot Chat', 'hidden': True, 'archived': False,
                  'pinned': False, 'unread': False, 'started': 1797508800, 'last_active': None, 'history': HISTORY}}
CHAT_SEQ = [0]
DEFAULT_META = {'hermes-bots': {'display_name': 'Hermes'}}   # the default bot's ui_meta
BOTS = {}        # more bots, by profile name: their ui_meta and description (POST /__fixture/bots)
# Bot Profiles (spec 3x-morepages §10): each profile's SOUL.md with a revision, and a switch to refuse a save.
SOULS = {'default': {'content': 'You are Hermes, a helpful assistant.\n', 'rev': 1}}
PROFILE_FAIL = {'soul': False}
PROFILE_CONFIGURE = {'applied_false': False, 'refuse': '', 'code': 5064}   # POST /__fixture/profiles-configure
META_REVISIONS = {}  # profile -> {ui_meta key: revision}, as Hermes counts each write of a key
DELETED_PROFILES = set()   # deleted here: gone from every list, even if a late chat still names it
PROFILE_NAME = re.compile(r'^[a-z0-9][a-z0-9_-]*$')
# Hermes 0.22.3's revision fence on session edits, off unless POST /__fixture/fence turns it on: every PATCH and
# DELETE then needs the revision GET …/mutation-snapshot gave, and a fresh request id. "conflict" refuses the next
# fenced edit once with revision_conflict, as if another app changed the chat first.
FENCE = {'on': False, 'conflict': 0, 'refused': 0, 'accepted': 0, 'generation': 1}
ROW_SEQ = [0]    # the last row id handed out
TURN = {'cancel': threading.Event(), 'partial': '', 'unwind': 0.3, 'redirect': None}   # the turn in flight, as far as it has streamed
RUNNING = threading.Event()   # a turn is running
REDIRECT = {'redirect': 'redirected', 'steer': 'queued'}   # how session.redirect and session.steer answer
SPEAK = {'fail': None}
FILES = {}       # the gateway's files, by path: what uploads stored and downloads read
# Each bot's projects, by profile: [{id, label, path, isAuto}] (POST /__fixture/projects). A profile listed in
# PROJECTS_OFF answers -32601 to projects.*, like a Hermes without projects.
PROJECTS = {}
PROJECTS_OFF = set()
# Session worktrees (Hermes 1.0, session.worktrees): POST /__fixture/worktrees {"sessions": {id: [...]}, "unsupported": bool}.
WORKTREES = {'unsupported': False, 'sessions': {}}
# Presence (spec 3x-presence): the browser plugin's list and its activity sockets, POST /__fixture/presence.
PRESENCE = {'plugin': True, 'browsers': []}
PLUGIN_SOCKETS = []
# Shared browser (browser plugin protocol 3): the watch socket's state and calls, POST /__fixture/browser-watch.
WATCH_SOCKETS = []
WATCH_STATE = {
    'tabs': [{'id': 'tab-1', 'title': 'Example Sign In', 'url': 'https://www.example.test/sign-in'},
             {'id': 'tab-2', 'title': 'Docs', 'url': 'https://example.test/docs'}],
    'tab': 'tab-1', 'follow': True, 'control': {'state': 'bot', 'mine': False, 'epoch': 1}, 'ask': None,
    'view': None, 'frame_seq': 0,
}
WATCH_JPEG_B64 = ('/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/'
                  '2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAACAAIDASIAAhEBAxEB/8QAHwAAAQUBAQEB'
                  'AQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6'
                  'Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP0'
                  '9fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl'
                  '8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna'
                  '4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDi6KKK+ZP3E//Z')
# Terminal (HQ's spec docs/spec/terminal.md): the hermes-hq-push terminal socket and status, POST /__fixture/terminal.
TERMINAL = {'addon': 'ready', 'supported': True, 'off': False, 'blocked': False, 'full': False, 'echo': True,
            'dials': 0, 'calls': [], 'sockets': [], 'sessions': {}}
# Each bot's capabilities, by profile (POST /__fixture/capabilities): {"skills": [...], "toolsets": [...],
# "servers": [...] (with "status"), "plugins": [...]}, and "refuse": {name: [status, detail]} to refuse a write.
CAPS = {}
CAPS_REFUSE = {}


def caps_refused(profile, name):
    return CAPS_REFUSE.get(f'{profile}/{name}') or CAPS_REFUSE.get(name)
# POST /__fixture/skill-hub: uninstall_refuse / install_refuse are 409 details; install_outcomes maps an
# identifier to {exit, lines} for its next install, like the security-scan gate refusing one.
SKILL_HUB = {'uninstall_refuse': '', 'install_refuse': '', 'install_outcomes': {}}
# POST /__fixture/plugin-install: what plugins.manage install answers and adds.
PLUGIN_INSTALL = {'missing_env': [], 'restart_required': True, 'warnings': [], 'name': '', 'key': '',
                  'refuse': '', 'delay': 0.0}
# POST /__fixture/connector-add: refuse the next mcp.servers.add with a code/sentence, or make reload.mcp fail.
CONNECTOR_ADD = {'refuse': '', 'code': 4090, 'reload_fail': False, 'add_fail_count': 0, 'add_code': 5000, 'add_message': 'add failed'}
# POST /__fixture/connector-oauth: how mcp.servers.oauth.* answers (redirect check, denial, polling failures).
CONNECTOR_OAUTH = {'old_redirect': False, 'approve': True, 'error_message': '', 'tools': 4, 'pending_polls': 0,
                   'start_refuse': '', 'start_code': 4001, 'poll_fail': False}
OAUTH_SESSIONS = {}
# POST /__fixture/connector-config: mcp_servers for GET /api/config and connector logs for GET /api/logs.
CONNECTOR_CONFIG = {'servers': {}, 'config_fail': False, 'logs_mcp': [], 'logs_agent': [],
                    'logs_fail': False, 'logs_no_file': False}
# Rows removed from the connector list, so remove-then-add keeps a test server's test_tools.
REMOVED_SERVER_ROWS = {}
# Tools: yearly call counts for /api/analytics/usage and toolset setup fixture state (POST /__fixture/tool-usage,
# POST /__fixture/toolset-config, HQ's spec 3x-capabilities §4 and §4.3).
CAPS_USAGE = {'tools': [], 'fail': False}
TOOLSET_CONFIG = {}          # profile → toolset name → config answer
TOOLSET_MODELS = {}          # profile → toolset name → models answer
TOOLSET_MODEL_CURRENT = {}   # profile → toolset name → current model id
TOOLSET_FIXTURE = {'config_fail': False, 'models_fail': False, 'terminal_fail': False,
                   'setup_exit': 0, 'setup_lines': []}
TERMINAL_FIXTURE = {'active': 'local', 'backends': []}


def sync_toolset_configured(profile=None):
    profiles = [profile] if profile is not None else list(TOOLSET_CONFIG)
    for profile in profiles:
        toolsets = TOOLSET_CONFIG.get(profile, {})
        by_name = {row.get('name'): row for row in CAPS.get(profile, {}).get('toolsets', [])}
        for name, config in toolsets.items():
            toolset = by_name.get(name)
            if not toolset or 'configured' not in toolset:
                continue
            active_name = config.get('active_provider')
            active = next((p for p in config.get('providers') or [] if p.get('name') == active_name), None)
            if active and active.get('env_vars'):
                toolset['configured'] = all(env_is_set(profile, v.get('key'))
                                            for v in active['env_vars'])
            elif active and active.get('post_setup'):
                toolset['configured'] = active.get('status') == 'ready'
DEFAULT_PROFILE = {'description': ''}  # the default bot's description (profiles.configure)


# Status & Maintenance and Usage (HQ's spec 3x-morepages §15): the agent's log, the doctor's run, and 90 days of use.
LOG_LINES = ['2026-12-20 09:15:00,101 INFO gateway.run: started',
             '2026-12-20 09:15:02,123 WARNING gateway.telegram: slow poll',
             '2026-12-20 09:15:03,456 ERROR gateway.discord: token rejected',
             '2026-12-20 09:16:00,000 INFO agent: turn finished']
# Actions on the gateway's computer, by name: when each started, how long it runs, its lines and exit code.
ACTIONS = {}
UPDATED = [False]
# The Update Hermes sheet: how Hermes is installed here, its update channel, and whether an update changes the version.
UPDATE = {'channel': 'stable', 'selectable': True, 'can_apply': True, 'method': 'git', 'bump': True,
          'wait_bots': 0, 'cancel_fail': ''}
UPDATE_COMMITS = [{'sha': '2bd378e1', 'summary': 'Gateways drain before an update and say who they are waiting on', 'author': 'hermes'},
                  {'sha': '91a0c2f4', 'summary': 'Update receipts name the version installed', 'author': 'hermes'},
                  {'sha': 'e8de2c17', 'summary': 'Faster session lists on large profiles', 'author': 'hermes'}]


def update_check():
    behind = 0 if UPDATED[0] else (5 if UPDATE['channel'] == 'canary' else 3)
    commits = [] if behind == 0 else UPDATE_COMMITS + ([{'sha': 'c0ffee12', 'summary': 'Canary: a new model picker', 'author': 'hermes'},
                                                        {'sha': 'c0ffee13', 'summary': 'Canary: faster startup', 'author': 'hermes'}]
                                                       if UPDATE['channel'] == 'canary' else [])
    check = {'behind': behind, 'update_available': behind > 0, 'can_apply': UPDATE['can_apply'],
             'current_version': '0.23.0' if UPDATED[0] and UPDATE['bump'] else '0.22.3', 'install_method': UPDATE['method'],
             'channel': UPDATE['channel'], 'channel_selectable': UPDATE['selectable'], 'commits': commits}
    if not UPDATE['can_apply']:
        check['update_command'] = 'docker pull nousresearch/hermes-agent:latest'
        check['message'] = 'Hermes runs in Docker here.'
    return check
# Spawn Tree: what delegation.status answers, by profile (POST /__fixture/delegation).
DELEGATION = {}
# Webhooks: the receiver and its subscriptions (POST /__fixture/webhooks), and what was written to them.
WEBHOOKS = {'enabled': True, 'subscriptions': [
    {'name': 'github-push', 'description': 'Review new pushes', 'events': ['push'], 'deliver': 'github_comment', 'enabled': True},
    {'name': 'alerts', 'description': '', 'events': [], 'deliver': 'telegram', 'enabled': False}]}


# Messaging: the apps a bot can be messaged through, and who has asked to message it (POST /__fixture/messaging).
def messaging_platforms():
    return [
        {'id': 'slack', 'name': 'Slack', 'description': 'Message your bot in Slack.', 'configured': True, 'enabled': True,
         'state': 'connected', 'gateway_running': True, 'docs_url': 'https://hermes.example/docs/slack',
         'env_vars': [{'key': 'SLACK_BOT_TOKEN', 'prompt': 'Bot Token', 'description': 'From your Slack app.', 'is_password': True,
                       'is_set': True, 'redacted_value': 'xoxb-…a1b2', 'required': True}]},
        {'id': 'telegram', 'name': 'Telegram', 'description': 'Message your bot from Telegram.', 'configured': False, 'enabled': False,
         'docs_url': 'https://hermes.example/docs/telegram',
         'env_vars': [{'key': 'TELEGRAM_BOT_TOKEN', 'prompt': 'Bot Token', 'description': 'From BotFather.', 'is_password': True,
                       'is_set': False, 'required': True, 'url': 'https://t.me/BotFather'},
                      {'key': 'TELEGRAM_HOME_CHANNEL', 'prompt': 'Home Channel', 'description': 'Where the bot posts first.',
                       'is_password': False, 'is_set': False, 'advanced': True}]},
        {'id': 'email', 'name': 'Email', 'configured': True, 'enabled': False, 'env_vars': []},
        {'id': 'discord', 'name': 'Discord', 'configured': True, 'enabled': True, 'state': 'error',
         'error_message': 'token rejected', 'env_vars': []}]


MESSAGING = {'default': messaging_platforms(), 'writer': messaging_platforms()[:1]}
PAIRING = {'pending': [{'platform': 'slack', 'user_id': 'U1', 'user_name': 'Ana', 'request_id': 'r1', 'age_minutes': 3},
                       {'platform': 'slack', 'user_id': 'U2', 'user_name': 'Ben', 'request_id': 'r2', 'age_minutes': 0},
                       {'platform': 'telegram', 'user_id': 'T9', 'user_name': 'Tess', 'request_id': 'r9', 'age_minutes': 40}],
           'approved': [{'platform': 'slack', 'user_id': 'U7', 'user_name': 'Cy'}]}

# Star Map: a graph of `size` nodes in 12 categories (POST /__fixture/graph {"nodes": 0 | 60 | 2000}).
GRAPH = {'nodes': 60}


def learning_graph(size):
    categories = ['coding', 'research', 'writing', 'devops', 'data', 'design', 'email', 'calendar', 'finance', 'travel',
                  'health', 'home'][:max(1, min(12, size // 5 or 1))]
    nodes, edges = [], []
    for i in range(size):
        category = categories[i % len(categories)]
        nodes.append({'id': 'skill-%d' % i, 'label': '%s skill %d' % (category.title(), i), 'kind': 'skill',
                      'category': category, 'useCount': (i * 7) % 23, 'state': 'active',
                      'createdBy': 'agent' if i % 4 == 0 else 'learn' if i % 4 == 1 else 'user', 'pinned': i % 17 == 0})
        if i:
            edges.append({'source': 'skill-%d' % i, 'target': 'skill-%d' % (i // 2)})
    if size:
        nodes.append({'id': 'memory-user', 'label': 'About you', 'kind': 'memory', 'category': 'memory', 'useCount': 0,
                      'memorySource': 'profile'})
        nodes.append({'id': 'gone', 'label': 'A removed skill', 'kind': 'skill', 'category': 'coding', 'useCount': 0})
    memory = [{'source': 'memory', 'title': 'Prefers short replies', 'body': 'Keep answers brief.'},
              {'source': 'memory', 'title': 'Long note', 'body': 'Line\n' * 30}] if size else []
    return {'nodes': nodes, 'edges': edges, 'memory': memory, 'clusters': [], 'stats': {}}

# Import Sessions: Claude Code and Codex conversations on the gateway's computer (POST /__fixture/foreign
# {"count": N, "error": true}). Importing one makes a chat of it; one is already in Hermes.
FOREIGN = {'count': 120, 'error': False, 'imported': {'claude-0004': 'imported-0004'}}


def foreign_rows():
    rows = []
    for i in range(FOREIGN['count']):
        source = 'claude' if i % 3 else 'codex'
        handle = '%s-%04d' % (source, i)
        rows.append({'id': handle, 'source': source, 'label': 'Claude Code' if source == 'claude' else 'Codex',
                     'title': '' if i % 11 == 5 else 'Fix the login page %d' % i, 'cwd': '/home/me/project%d' % (i % 4),
                     'mtime': 1797500000 - i * 3600, 'turn_count': 0 if i == 7 else (i % 9) + 2,
                     'excerpt': 'We changed the form so the password field keeps its value.'})
    return rows

# Files and Review: a small made-up tree, and what changed in it (only /home/hermes/projects/site is a Git folder).
SITE = '/home/hermes/projects/site'
TREE = {'/home/hermes': ['projects', '.hermes'], '/home/hermes/projects': ['site', 'notes'],
        SITE: ['src', 'README.md', 'big.log', 'logo.png', 'secret'], SITE + '/src': ['app.py', 'util'],
        SITE + '/src/util': ['strings.py'], '/home/hermes/projects/notes': ['todo.txt'], '/': ['home'], '/home': ['hermes'],
        '/home/hermes/.hermes': []}
TEXTS = {SITE + '/README.md': '# Site\n\nA small site.\n', SITE + '/src/app.py': 'print("hello")\n',
         SITE + '/src/util/strings.py': 'WORDS = []\n', '/home/hermes/projects/notes/todo.txt': 'Buy milk\n',
         # Opened by path only (not listed): a sheet.
         SITE + '/sales.csv': 'Region,Units,Revenue\nNorth,12,"$1,200.50"\nSouth,3,$80\n"West, far",40,$5\n'}
CHANGES = [{'path': 'src/app.py', 'added': 3, 'removed': 1, 'status': 'M', 'staged': False},
           {'path': 'NEW.md', 'added': 5, 'removed': 0, 'status': '?', 'staged': False}]
FILES[SITE + '/logo.png'] = b'\x89PNG\r\n\x1a\n' + b'\x00' * 32
# Opened by path only: a workbook (tests/fixtures/files/make-sales-xlsx.py writes it).
FILES[SITE + '/sales.xlsx'] = (pathlib.Path(__file__).resolve().parent.parent / 'files' / 'sales.xlsx').read_bytes()


def begin_action(name, seconds, lines, exit_code=0, then=None, extra=None):
    ACTIONS[name] = {'started': time.time(), 'seconds': seconds, 'lines': lines, 'exit': exit_code, 'then': then}
    if extra:
        ACTIONS[name].update(extra)
    STATE['actions'].append(name)


def drop_sockets():
    # As a restarting gateway does: every socket closes, and the client dials again.
    with LOCK:
        live = list(SOCKETS)
    for sock in live:
        try:
            sock.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


def usage_of(days):
    today = time.gmtime()
    start = time.mktime((today.tm_year, today.tm_mon, today.tm_mday, 12, 0, 0, 0, 0, -1))
    daily = []
    for back in range(days - 1, -1, -1):
        day = time.strftime('%Y-%m-%d', time.localtime(start - back * 86400))
        daily.append({'day': day, 'input_tokens': 1000 * (back % 5), 'output_tokens': 200 * (back % 5), 'sessions': back % 3})
    return {'period_days': days,
            'totals': {'total_input': sum(d['input_tokens'] for d in daily), 'total_output': sum(d['output_tokens'] for d in daily),
                       'total_sessions': sum(d['sessions'] for d in daily), 'total_estimated_cost': 0.42 * days},
            'daily': daily,
            'by_model': [{'model': 'claude-sonnet-5', 'input_tokens': 9000, 'output_tokens': 3000, 'sessions': 4, 'estimated_cost': 1.5},
                         {'model': 'gpt-6-mini', 'input_tokens': 500, 'output_tokens': 120}],
            'skills': {'summary': {}, 'top_skills': [{'skill': 'arxiv', 'total_count': 12}, {'skill': 'blender', 'view_count': 2, 'manage_count': 1}]},
            'tools': list(CAPS_USAGE.get('tools') or [])}


# The slash menu (HQ's spec 3x-composer §9): a small commands catalog, its skills, and options for /reasoning.
SLASH_CATEGORIES = [
    ('Session', [('/new', 'Start a new session (usage: /new [name])'), ('/retry', 'Retry the last message'),
                 ('/compress', 'Manually compress conversation context (usage: /compress [focus topic])'),
                 ('/status', 'Show session info')]),
    ('Configuration', [('/model', 'Switch model for this session (usage: /model [model])'),
                       ('/reasoning', 'Manage reasoning effort and display (usage: /reasoning [level|show|hide])')]),
]
SLASH_MODES = {'/new': 'text', '/compress': 'text', '/reasoning': 'options', '/model': None}
SLASH_SKILLS = {'/release-notes': 'Draft release notes from the changelog'}
SLASH_OPTIONS = {'/reasoning': ['low', 'medium', 'high', 'show', 'hide']}


def slash_catalog():
    pairs = [[c, d] for _, rows in SLASH_CATEGORIES for c, d in rows] + [[c, d] for c, d in SLASH_SKILLS.items()]
    commands = {c: {'argument_mode': SLASH_MODES.get(c)} for _, rows in SLASH_CATEGORIES for c, _ in rows}
    commands['/model']['desktop'] = 'hidden'
    return {'pairs': pairs, 'categories': [{'name': n, 'pairs': [[c, d] for c, d in rows]} for n, rows in SLASH_CATEGORIES],
            'commands': commands, 'skills': {c: {'usage': 1} for c in SLASH_SKILLS}, 'skill_count': len(SLASH_SKILLS)}


def caps_of(profile):
    return CAPS.setdefault(profile or 'default', {'skills': [], 'toolsets': [], 'servers': [], 'plugins': [],
                                                 'official': []})
# Speech to text (POST /api/audio/transcribe), set by POST /__fixture/stt: enabled (GET /api/config's stt.enabled),
# transcript (what it hears), status (an HTTP error to answer with); calls lists what came in.
VOICE = {'auto_tts': False}
# Live speech to text (WS /api/audio/transcribe-stream): mode "ok" (a partial per piece, the final at eos), "unsupported"
# (an error at once), "silent" (no final), "drop" (closes after the first piece); set by /__fixture/live_stt.
LIVE_STT = {'mode': 'ok', 'transcript': 'Call Dana about the roof', 'opens': 0, 'bytes': 0, 'hello': None, 'eos': 0}
# GPT-Live (HQ's spec 3x-gpt-live): the gateway's status and session routes. The session route keeps the offer and waits
# up to 20 s for a test's stand-in for OpenAI to post its answer (POST /__fixture/voice_live_answer). session "ok" or
# "none" (503, no key).
VOICE_LIVE = {'available': False, 'mode': 'chained', 'session': 'ok', 'offer': None, 'history': None, 'sessions': 0}
VOICE_LIVE_ANSWER = {'sdp': None, 'ready': threading.Event()}
# Grok Live (HQ's spec 3x-grok-live): the push add-on's status and session routes, and a fake xAI realtime socket at
# /__fake_xai/realtime. session "ok" or "none" (503 no_credentials); socket mode "ok" (the person asks one thing and the
# voice says the answer), "refuse" (an error before the setup is confirmed) or "drop" (closed once confirmed).
GROK = {'available': False, 'session': 'ok', 'mode': 'ok', 'request': "What's on my calendar today?", 'opens': 0,
        'protocol': None, 'setup': None, 'seed': [], 'appends': 0, 'outputs': [], 'news': [], 'responses': 0, 'cancels': 0}
# The rest of the voice settings: what GET /api/config answers with, and PUT /api/config merges into.
VOICE_CONFIG = {'stt': {'provider': 'local', 'local': {'model': 'base'}}, 'tts': {'provider': 'edge', 'edge': {'voice': 'en-US-AriaNeural'}},
                'put_fail': None}


def deep_merge(into, patch):
    for key, value in patch.items():
        if isinstance(value, dict) and isinstance(into.get(key), dict):
            deep_merge(into[key], value)
        else:
            into[key] = copy.deepcopy(value)  # the voice: section /api/config answers with (set by /__fixture/voice)
STT = {'enabled': True, 'transcript': 'Pick up milk on the way home.', 'status': None, 'calls': []}
UPLOAD = {'root': '/srv/hermes/workspace', 'status': None, 'copy': False, 'refuse_image': None}   # set by /__fixture/files
PENDING_IMAGES = []   # photos image.attach queued for the next prompt
MODEL = {'model': 'claude-sonnet-5', 'provider': 'anthropic', 'reasoning_effort': '', 'fast': False}   # the chat's
CATALOG = [   # model.options' providers, as HQ's menus fixture has them
    {'slug': 'anthropic', 'name': 'Anthropic', 'models': ['claude-sonnet-5', 'claude-opus-4-5-20251101', 'claude-haiku-4-5'],
     'is_current': True, 'authenticated': True,
     'pricing': {'claude-sonnet-5': {'input': '$3.00', 'output': '$15.00', 'cache': '$0.30', 'free': False},
                 'claude-opus-4-5-20251101': {'input': '$5.00', 'output': '$25.00', 'cache': '', 'free': False},
                 'claude-haiku-4-5': {'input': '$0.80', 'output': '$4.00', 'cache': '', 'free': False}},
     'capabilities': {'claude-sonnet-5': {'fast': True, 'reasoning': True, 'can_disable_reasoning': True},
                      'claude-haiku-4-5': {'fast': False, 'reasoning': False}}},
    {'slug': 'openai-codex', 'name': 'ChatGPT or Codex Subscription (Experimental)', 'aliases': ['codex'],
     'models': ['gpt-5.5', 'gpt-5.5-fast', 'gpt-5.5-mini'],
     'capabilities': {'gpt-5.5': {'fast': False, 'reasoning': True, 'can_disable_reasoning': False}}}]   # set by /__fixture/speak: what POST /api/audio/speak answers instead of a clip


def iso_in(seconds):
    return time.strftime('%Y-%m-%dT%H:%M:%S+00:00', time.gmtime(time.time() + seconds))


def catalog_answer():
    cat = copy.deepcopy(CATALOG)
    mode = PRICES_MODE['mode']
    for provider in cat:
        if provider['slug'] == 'openai-codex':
            continue
        if mode == 'fallback':
            provider.pop('pricing', None)
        elif mode == 'pending':
            provider.pop('pricing', None)
            provider['pricing_pending'] = True
    if USAGE['plans']:
        for provider in cat:
            if provider['slug'] == 'anthropic':
                provider['usage'] = {'windows': [
                    {'label': 'Session', 'used_percent': 40, 'resets_at': iso_in(5 * 3600), 'scope': 'account'},
                    {'label': 'Weekly', 'used_percent': 95.4, 'resets_at': iso_in(6 * 86400 + 5 * 3600)}]}
            elif provider['slug'] == 'openai-codex':
                provider['usage'] = {'windows': [], 'accounts': [
                    {'id': 'codex:a', 'label': 'work', 'state': 'ready',
                     'windows': [{'label': 'Weekly', 'used_percent': 14, 'resets_at': iso_in(6 * 86400 + 5 * 3600)}]},
                    {'id': 'codex:b', 'label': '', 'state': 'unknown', 'windows': []}]}
    if USAGE['balances']:
        cat.extend([
            {'slug': 'openrouter', 'name': 'OpenRouter', 'authenticated': True, 'models': ['moonshotai/kimi-k3'],
             'pricing': {'moonshotai/kimi-k3': {'input': '$2.00', 'output': '$10.00', 'cache': '$0.20', 'free': False}}},
            {'slug': 'nous', 'name': 'Nous Portal', 'authenticated': True, 'models': ['hermes-5']},
            {'slug': 'deepseek', 'name': 'DeepSeek', 'authenticated': True, 'models': ['deepseek-v4']}])
    return cat


def usage_output():
    lines = ['Usage: 12 calls · 48,210 in / 3,904 out · 52,114 total', 'Context: 31% of 100,000', '']
    if USAGE['routerBalance']:
        lines += ['Provider: openrouter', f'Credits balance: {USAGE["routerBalance"]}', '']
    return '\n'.join(lines).rstrip()


def session_usage_answer():
    if USAGE['noContext']:
        return {'total': 52114, 'input': 50000, 'output': 3904, 'calls': 12, 'cost_usd': 0.34}
    answer = {'total': 52114, 'input': 50000, 'output': 3904, 'context_used': 31000, 'context_max': 100000,
              'context_percent': 31, 'prompt': 48210, 'reasoning': 1280, 'calls': 12, 'compressions': 2,
              'cache_hit_pct': 62.5, 'avg_tps': 45.2, 'avg_latency_s': 2.4, 'cost_usd': 0.34,
              'cache_warm_until': int(time.time()) + 240}
    if USAGE['credits']:
        answer['credits_lines'] = ['Total usable: $7.50', '', '───']
    return answer


# models.dev's list prices, as GET https://models.dev/api.json serves them (reduced by Lookout).
MODELS_DEV = {'anthropic': {'models': {
    'claude-sonnet-5': {'cost': {'input': 3.0, 'output': 15.0, 'cache_read': 0.3}, 'limit': {'context': 1000000}},
    'claude-opus-4-5-20251101': {'cost': {'input': 5.0, 'output': 25.0}, 'limit': {'context': 200000}},
    'claude-haiku-4-5': {'cost': {'input': 0.8, 'output': 4.0}, 'limit': {'context': 200000}}}}}

# A bot's own Default Model: /api/model/options and /api/model/set?profile=. POST /__fixture/model changes these.
DEFAULT_MODEL_OPTIONS = [{'slug': 'anthropic', 'name': 'Anthropic', 'models': ['claude-sonnet-5'], 'authenticated': True}]
MODEL_FIXTURE = {'options': {}, 'fail': {}, 'confirm': False,
                 'confirm_message': 'This model costs more than most. Use it anyway?', 'set_fail': {}}
PROFILE_MODELS = {}         # profile → {'model','provider'} set through POST /api/model/set


# Settings › Providers: the gateway's keys, the accounts it's signed in to, and your own endpoints.
ENV = {'ANTHROPIC_API_KEY': {'description': 'Anthropic API key', 'category': 'provider', 'is_password': True, 'is_set': True,
                             'redacted_value': 'sk-a…1234', 'provider': 'anthropic', 'provider_label': 'Anthropic', 'provider_primary': True,
                             'url': 'https://console.anthropic.com/settings/keys'},
       'OPENROUTER_API_KEY': {'description': 'OpenRouter API key', 'category': 'provider', 'is_password': True, 'is_set': False,
                              'provider': 'openrouter', 'provider_label': 'OpenRouter', 'provider_primary': True,
                              'url': 'https://openrouter.ai/keys'},
       'DEEPSEEK_API_KEY': {'description': 'DeepSeek API key', 'category': 'provider', 'is_password': True, 'is_set': False,
                            'provider': 'deepseek', 'provider_label': 'DeepSeek', 'provider_primary': True},
       'FIRECRAWL_API_KEY': {'description': 'Firecrawl for web tools', 'category': 'tool', 'is_password': True, 'is_set': False}}
ENV_FIXTURE = {'fail_put': False, 'reveal_status': 0, 'reveal_detail': ''}   # POST /__fixture/env
ENV_BY_PROFILE = {}   # profile -> key -> {'is_set', 'redacted_value', 'value'} (each bot has its own .env)


def env_state(profile):
    p = profile or 'default'
    if p not in ENV_BY_PROFILE:
        ENV_BY_PROFILE[p] = {k: dict(v) for k, v in ENV.items()}
    return ENV_BY_PROFILE[p]


def env_is_set(profile, key):
    return bool(env_state(profile).get(key, {}).get('is_set'))
OAUTH = [{'id': 'openai-codex', 'name': 'ChatGPT or Codex Subscription', 'logged_in': True, 'account': 'Pro plan',
          'disconnectable': True, 'flow': 'device_code'},
         {'id': 'nous', 'name': 'Nous Portal', 'logged_in': False, 'flow': 'device_code'},
         {'id': 'claude-pro', 'name': 'Claude Pro', 'logged_in': False, 'flow': 'pkce', 'disconnectable': True},
         {'id': 'copilot', 'name': 'GitHub Copilot', 'logged_in': False, 'flow': 'external', 'cli_command': 'hermes auth add copilot'}]
# Provider sign-ins under way: session id -> {provider, status}. POST /__fixture/oauth {approve: provider} approves one.
SIGNINS = {}
AUTH_HEALTH = {'openai-codex': {'status': 'healthy', 'renews': True}}   # provider.auth.status; POST /__fixture/auth-health
ENDPOINTS = [{'id': 'home-server', 'name': 'Home Server', 'base_url': 'http://192.168.1.5:8080/v1', 'model': 'llama-3',
              'models': ['llama-3', 'qwen-2.5'], 'has_api_key': False, 'is_current': False, 'source': 'providers'}]


# HQ's hermes-hq-push add-on: the shared task list and its goals (tasks.py, goals.py; /api/plugins/hermes-hq-push).
# POST /__fixture/tasks {"installed": false} takes the add-on away; {"tasks": [...], "goals": [...], "sections": [...]}
# replaces them; {"edit": {"id": ..., fields}} changes one as another device would (its rev moves);
# GET /__fixture/tasks says what was written.
def _push_now():
    return time.strftime('%Y-%m-%dT%H:%M:%S+00:00', time.gmtime())


PUSH = {'installed': True, 'rev': 1, 'tasks': [], 'goals': [], 'sections': [
    {'id': 'work', 'name': 'Work', 'color': 'blue', 'icon': 'briefcase', 'today': True},
    {'id': 'home', 'name': 'Home', 'color': 'green', 'icon': 'house', 'today': True}],
    'writes': [], 'reads': 0}


def _push_task(fields):
    now = _push_now()
    task = {'id': uuid.uuid4().hex, 'rev': 1, 'title': '', 'notes': '', 'who': 'me', 'bot': None, 'status': 'open',
            'status_note': '', 'due': None, 'repeat': None, 'prep': False, 'steps': [], 'made': [], 'section': None,
            'position': time.time(), 'priority': 0, 'tags': [], 'alert': None, 'starts': None, 'goal': None,
            'milestone': None, 'created_at': now, 'updated_at': now, 'done_at': None, 'created_by': 'you', 'log': []}
    task.update(fields)
    return task


def _push_goal(fields):
    now = _push_now()
    goal = {'id': uuid.uuid4().hex, 'rev': 1, 'title': '', 'why': '', 'status': 'active', 'status_at': now,
            'color': 'blue', 'due': None, 'position': time.time(), 'measure': None, 'milestones': [],
            'created_at': now, 'updated_at': now, 'log': []}
    goal.update(fields)
    for m in goal['milestones']:
        m.setdefault('id', uuid.uuid4().hex[:12])
        m.setdefault('due', None)
        m.setdefault('done', False)
        m.setdefault('done_at', None)
    return goal


def push_rest(verb, path, query, body):
    if not PUSH['installed']:
        return 404, {'detail': 'Not Found'}
    rest = path[len('/api/plugins/hermes-hq-push'):]
    if rest == '/status' and verb == 'GET':
        return 200, {'tasks': True, 'task_goals': True}
    if rest == '/tasks' and verb == 'GET':
        PUSH['reads'] += 1
        since = query.get('since')
        if since is not None and int(since) >= PUSH['rev']:
            return 200, {'rev': PUSH['rev'], 'unchanged': True}
        return 200, {'rev': PUSH['rev'], 'tasks': copy.deepcopy(PUSH['tasks']), 'sections': copy.deepcopy(PUSH['sections']),
                     'goals': copy.deepcopy(PUSH['goals']), 'settings': {'enabled': True, 'sort': 'smart'},
                     'fields': True, 'lists': True, 'offers': []}
    if rest == '/tasks' and verb == 'POST':
        title = (body.get('title') or '').strip()
        if not title:
            return 422, {'detail': 'A task needs a title.'}
        task = _push_task({k: v for k, v in body.items() if k != 'source'})
        task['title'] = title
        PUSH['tasks'].append(task)
        PUSH['rev'] += 1
        PUSH['writes'].append({'verb': 'POST', 'path': rest, 'body': body})
        return 200, task
    m = re.fullmatch(r'/tasks/([0-9a-z_-]+)', rest)
    if m and verb in ('PATCH', 'DELETE'):
        task = next((t for t in PUSH['tasks'] if t['id'] == m.group(1)), None)
        PUSH['writes'].append({'verb': verb, 'path': rest, 'body': body})
        if task is None:
            return 404, {'detail': 'No such task.'}
        if verb == 'DELETE':
            PUSH['tasks'].remove(task)
            PUSH['rev'] += 1
            return 200, {'ok': True}
        if body.get('rev') != task['rev']:
            return 409, {'detail': {'task': copy.deepcopy(task)}}
        for key, value in body.items():
            if key != 'rev':
                task[key] = value
        if body.get('status') == 'done':
            task['done_at'] = _push_now()
        elif 'status' in body:
            task['done_at'] = None
        if body.get('goal', 'unset') is None:
            task['milestone'] = None
        task['rev'] += 1
        task['updated_at'] = _push_now()
        PUSH['rev'] += 1
        return 200, copy.deepcopy(task)
    if rest == '/goals' and verb == 'POST':
        title = (body.get('title') or '').strip()
        if not title:
            return 422, {'detail': 'A goal needs a name.'}
        goal = _push_goal(dict(body, title=title))
        if goal.get('measure'):
            goal['measure'] = dict({'unit': '', 'start': 0, 'target': 0, 'now': goal['measure'].get('start', 0),
                                    'at': _push_now(), 'source': 'you', 'history': []}, **goal['measure'])
        PUSH['goals'].append(goal)
        PUSH['rev'] += 1
        PUSH['writes'].append({'verb': 'POST', 'path': rest, 'body': body})
        return 200, goal
    m = re.fullmatch(r'/goals/([0-9a-z_-]+)', rest)
    if m and verb in ('PATCH', 'DELETE'):
        goal = next((g for g in PUSH['goals'] if g['id'] == m.group(1)), None)
        PUSH['writes'].append({'verb': verb, 'path': rest, 'body': body})
        if goal is None:
            return 404, {'detail': 'No such goal.'}
        if verb == 'DELETE':
            PUSH['goals'].remove(goal)
            for t in PUSH['tasks']:
                if t.get('goal') == goal['id']:
                    t['goal'] = None
                    t['milestone'] = None
            PUSH['rev'] += 1
            return 200, {'ok': True}
        if body.get('rev') != goal['rev']:
            return 409, {'detail': {'goal': copy.deepcopy(goal)}}
        for key, value in body.items():
            if key in ('rev', 'measure_now', 'measure', 'milestones'):
                continue
            goal[key] = value
        if 'status' in body:
            goal['status_at'] = _push_now()
        if 'measure' in body:
            if body['measure'] is None:
                goal['measure'] = None
            else:
                goal['measure'] = dict(goal.get('measure') or {'unit': '', 'start': 0, 'target': 0, 'now': 0,
                                                                'history': [], 'source': 'you'}, **body['measure'])
        if 'measure_now' in body and goal.get('measure'):
            goal['measure']['now'] = body['measure_now']
            goal['measure']['history'] = (goal['measure'].get('history') or []) + [{'at': _push_now(), 'value': body['measure_now']}]
        if 'milestones' in body:
            known = {x['id']: x for x in goal['milestones']}
            out = []
            for x in body['milestones']:
                row = dict(known.get(x.get('id') or '', {}), **x)
                row['id'] = row.get('id') or uuid.uuid4().hex[:12]
                row.setdefault('due', None)
                row['done_at'] = (row.get('done_at') or _push_now()) if row.get('done') else None
                out.append(row)
            goal['milestones'] = out
        goal['rev'] += 1
        goal['updated_at'] = _push_now()
        PUSH['rev'] += 1
        return 200, copy.deepcopy(goal)
    return 404, {'detail': 'Not Found'}


def push_fixture(body):
    if 'installed' in body:
        PUSH['installed'] = bool(body['installed'])
    if 'sections' in body:
        PUSH['sections'] = body['sections']
    if 'tasks' in body:
        PUSH['tasks'] = [_push_task(t) for t in body['tasks']]
    if 'goals' in body:
        PUSH['goals'] = [_push_goal(g) for g in body['goals']]
    if 'edit' in body:
        edit = dict(body['edit'])
        ident = edit.pop('id')
        target = next((t for t in PUSH['tasks'] + PUSH['goals'] if t['id'] == ident), None)
        if target is not None:
            target.update(edit)
            target['rev'] += 1
    PUSH['rev'] += 1
    return {'ok': True, 'rev': PUSH['rev']}


def providers_rest(verb, path, body, profile='default'):
    """/api/env, /api/env/reveal, /api/providers/oauth and /api/providers/custom-endpoints, as Settings › Providers uses them."""
    if path == '/api/env':
        if verb == 'GET':
            state = env_state(profile)
            answer = {}
            for key, row in ENV.items():
                out = dict(row)
                cur = state.get(key)
                out['is_set'] = bool(cur.get('is_set')) if cur is not None else False
                if cur is not None and cur.get('redacted_value') and out['is_set']:
                    out['redacted_value'] = cur['redacted_value']
                else:
                    out.pop('redacted_value', None)
                answer[key] = out
            return 200, answer
        key = (body or {}).get('key') or ''
        state = env_state(profile)
        if key not in ENV and key not in state:
            if verb == 'PUT':
                ENV[key] = {'description': key, 'category': 'custom', 'is_password': True, 'is_set': False}
            else:
                return 404, {'detail': f'Unknown key: {key}'}
        if verb == 'PUT' and ENV_FIXTURE.get('fail_put'):
            STATE['env_writes'].append({'verb': 'PUT_FAILED', 'key': key, 'set': bool((body or {}).get('value')), 'profile': profile})
            return 500, {'detail': 'Could not save the key'}
        STATE['env_writes'].append({'verb': verb, 'key': key, 'set': bool((body or {}).get('value')), 'profile': profile})
        if verb == 'PUT':
            value = (body or {}).get('value') or ''
            if not value:
                return 422, {'detail': 'A value is required'}
            state[key] = {'is_set': True, 'redacted_value': value[:4] + '…' + value[-4:], 'value': value}
            sync_toolset_configured(profile)
            return 200, {'ok': True}
        if verb == 'DELETE':
            state[key] = {'is_set': False}
            sync_toolset_configured(profile)
            return 200, {'ok': True}
    if path == '/api/env/reveal' and verb == 'POST':
        key = (body or {}).get('key') or ''
        STATE['env_reveals'].append({'profile': profile, 'key': key})
        if ENV_FIXTURE.get('reveal_status'):
            return int(ENV_FIXTURE['reveal_status']), {'detail': ENV_FIXTURE.get('reveal_detail') or 'reveal failed'}
        cur = env_state(profile).get(key) or {}
        value = cur.get('value') or ''
        if not cur.get('is_set') or not value:
            return 404, {'detail': f'{key} is not set on {profile}'}
        return 200, {'ok': True, 'key': key, 'value': value}
    if path == '/api/providers/oauth' and verb == 'GET':
        return 200, {'providers': OAUTH}
    if path.startswith('/api/providers/oauth/sessions/') and verb == 'DELETE':
        ident = unquote(path[len('/api/providers/oauth/sessions/'):])
        STATE['env_writes'].append({'verb': 'CANCEL_SIGNIN', 'key': ident})
        SIGNINS.pop(ident, None)
        return 200, {'ok': True}
    if path.startswith('/api/providers/oauth/') and verb in ('POST', 'GET') and ('/start' in path or '/poll/' in path or path.endswith('/submit')):
        rest = path[len('/api/providers/oauth/'):]
        ident = unquote(rest.split('/')[0])
        row = next((r for r in OAUTH if r['id'] == ident), None)
        if row is None:
            return 404, {'detail': 'Unknown provider'}
        if rest.endswith('/start'):
            if row.get('flow') not in ('pkce', 'device_code'):
                return 400, {'detail': f"{row['name']} signs in on the gateway's computer"}
            sid = f'sess-{ident}-{len(SIGNINS) + 1}'
            SIGNINS[sid] = {'provider': ident, 'status': 'pending'}
            STATE['env_writes'].append({'verb': 'START_SIGNIN', 'key': ident})
            answer = {'session_id': sid, 'flow': row['flow'], 'expires_in': 600}
            if row['flow'] == 'pkce':
                answer['auth_url'] = 'https://login.example/authorize?client=hermes'
            else:
                answer['verification_uri'] = 'https://portal.example/device'
                answer['user_code'] = 'ABCD-1234'
            return 200, answer
        if '/poll/' in rest:
            sid = unquote(rest.split('/poll/')[1])
            signin = SIGNINS.get(sid)
            if signin is None:
                return 404, {'status': 'expired', 'message': 'This sign-in has expired. Start again.'}
            return 200, {'status': signin['status']}
        body = body or {}
        signin = SIGNINS.get(body.get('session_id') or '')
        if signin is None:
            return 404, {'status': 'expired', 'message': 'This sign-in has expired. Start again.'}
        if (body.get('code') or '').strip() != 'good-code':
            return 200, {'status': 'error', 'message': 'That code wasn’t accepted.'}
        signin['status'] = 'approved'
        row['logged_in'] = True
        row['account'] = 'Max plan'
        return 200, {'status': 'approved'}
    if path.startswith('/api/providers/oauth/') and verb == 'DELETE':
        ident = unquote(path[len('/api/providers/oauth/'):])
        for row in OAUTH:
            if row['id'] == ident:
                STATE['env_writes'].append({'verb': 'SIGNOUT', 'key': ident})
                row['logged_in'] = False
                return 200, {'ok': True, 'provider': ident}
        return 404, {'detail': 'Unknown provider'}
    if path == '/api/providers/custom-endpoints' and verb == 'GET':
        return 200, {'endpoints': ENDPOINTS, 'current': {'provider': 'anthropic', 'model': 'claude-sonnet-5'}}
    if path == '/api/providers/custom-endpoints/validate' and verb == 'POST':
        body = body or {}
        base = (body.get('base_url') or '').rstrip('/')
        STATE['env_writes'].append({'verb': 'VALIDATE_ENDPOINT', 'key': base, 'key_sent': 'api_key' in body})
        if 'unreachable' in base:
            return 200, {'ok': False, 'reachable': False, 'message': 'Nothing answered at that address.'}
        resolved = base if base.endswith('/v1') else base + '/v1'
        return 200, {'ok': True, 'reachable': True, 'message': 'Connected. 2 models found.', 'models': ['qwen-2.5', 'llama-3.3'],
                     'model_details': [{'id': 'qwen-2.5'}, {'id': 'llama-3.3'}], 'resolved_base_url': resolved,
                     'transport_checked': 'chat_completions'}
    if path == '/api/providers/custom-endpoints' and verb == 'POST':
        body = body or {}
        name, base, model = (body.get('name') or '').strip(), (body.get('base_url') or '').strip(), (body.get('model') or '').strip()
        if not name or not base or not model:
            return 422, {'detail': 'A name, an address and a model are needed'}
        STATE['env_writes'].append({'verb': 'SAVE_ENDPOINT', 'key': body.get('id') or name,
                                    'key_sent': 'api_key' in body, 'key_removed': body.get('api_key') == '',
                                    'context': body.get('context_length', 'absent'), 'mode': body.get('api_mode')})
        ident = body.get('id') or name.lower().replace(' ', '-')
        row = next((r for r in ENDPOINTS if r['id'] == ident), None)
        if row is None:
            row = {'id': ident, 'models': [], 'has_api_key': False, 'is_current': False, 'source': 'providers'}
            ENDPOINTS.append(row)
        row.update({'name': name, 'base_url': base, 'model': model, 'api_mode': body.get('api_mode') or ''})
        if model not in row['models']:
            row['models'].insert(0, model)
        if 'api_key' in body:
            row['has_api_key'] = bool(body['api_key'])
        if 'context_length' in body:
            if body['context_length'] is None:
                row.pop('context_length', None)
            else:
                row['context_length'] = body['context_length']
        return 200, {'ok': True, 'endpoints': ENDPOINTS}
    if path.startswith('/api/providers/custom-endpoints/') and path.endswith('/activate') and verb == 'POST':
        ident = unquote(path[len('/api/providers/custom-endpoints/'):-len('/activate')])
        if not any(r['id'] == ident for r in ENDPOINTS):
            return 404, {'detail': 'Unknown endpoint'}
        for r in ENDPOINTS:
            r['is_current'] = r['id'] == ident
        STATE['env_writes'].append({'verb': 'ACTIVATE_ENDPOINT', 'key': ident})
        return 200, {'ok': True}
    if path.startswith('/api/providers/custom-endpoints/') and verb == 'DELETE':
        ident = unquote(path[len('/api/providers/custom-endpoints/'):])
        before = len(ENDPOINTS)
        ENDPOINTS[:] = [row for row in ENDPOINTS if row['id'] != ident]
        if len(ENDPOINTS) == before:
            return 404, {'detail': 'Unknown endpoint'}
        STATE['env_writes'].append({'verb': 'DELETE_ENDPOINT', 'key': ident})
        return 200, {'ok': True}
    return 404, {'detail': 'Not found'}


# Tools setup (§4.3): config, provider choice, one-time install, models and terminal backends.
def _toolset_config(profile, name):
    return TOOLSET_CONFIG.setdefault(profile, {}).get(name)


def _mark_provider_ready(profile, toolset, key):
    config = _toolset_config(profile, toolset)
    if not config:
        return
    for provider in config.get('providers') or []:
        if provider.get('post_setup') == key:
            provider['status'] = 'ready'


def toolset_rest(verb, path, profile, query, body):
    body = body or {}
    if verb == 'GET' and path.startswith('/api/tools/toolsets/') and path.endswith('/config'):
        name = unquote(path[len('/api/tools/toolsets/'):-len('/config')])
        with LOCK:
            STATE['toolset_config_reads'].append({'profile': profile, 'name': name})
            if TOOLSET_FIXTURE.get('config_fail'):
                return 500, {'detail': 'setup failed'}
            config = _toolset_config(profile, name)
            if config is None:
                return 404, {'detail': 'Toolset config not available'}
            answer = copy.deepcopy(config)
            for provider in answer.get('providers') or []:
                for var in provider.get('env_vars') or []:
                    env_key = var.get('key')
                    if env_key in ENV:
                        var['is_set'] = env_is_set(profile, env_key)
            sync_toolset_configured()
            return 200, answer
    if verb == 'PUT' and path.startswith('/api/tools/toolsets/') and path.endswith('/provider'):
        name = unquote(path[len('/api/tools/toolsets/'):-len('/provider')])
        provider = body.get('provider') or ''
        capability = body.get('capability')
        with LOCK:
            STATE['toolset_provider_writes'].append({'profile': profile, 'name': name, 'provider': provider,
                                                      'capability': capability})
            config = _toolset_config(profile, name)
            if config is None:
                return 404, {'detail': 'Toolset config not available'}
            row = next((p for p in config.get('providers') or [] if p.get('name') == provider), None)
            if row is None:
                return 400, {'detail': f'Unknown provider: {provider}'}
            if capability in ('search', 'extract'):
                config['active_search_backend' if capability == 'search' else 'active_extract_backend'] = row.get('web_backend')
            else:
                config['active_provider'] = provider
                for p in config.get('providers') or []:
                    p['is_active'] = p.get('name') == provider
            answer = {'ok': True, 'name': name, 'provider': provider}
            if row.get('requires_nous_auth') and not config.get('nous_signed_in'):
                answer.update({'needs_nous_auth': True, 'feature': 'web'})
            return 200, answer
    if verb == 'POST' and path.startswith('/api/tools/toolsets/') and path.endswith('/post-setup'):
        name = unquote(path[len('/api/tools/toolsets/'):-len('/post-setup')])
        key = body.get('key') or ''
        with LOCK:
            STATE['toolset_post_setups'].append({'profile': profile, 'name': name, 'key': key})
            exit_code = int(TOOLSET_FIXTURE.get('setup_exit') or 0)
            configured = list(TOOLSET_FIXTURE.get('setup_lines') or [])
            lines = [(0, text) for text in configured] if configured else (
                [(0, 'Preparing ' + key), (0.25, 'Installed ' + key)] if exit_code == 0
                else [(0, 'Preparing ' + key), (0.25, 'Setup failed for ' + key)])
            begin_action('tools-post-setup', 0.25, lines, exit_code=exit_code,
                         then=lambda: _mark_provider_ready(profile, name, key))
        return 200, {'ok': True, 'name': 'tools-post-setup', 'key': key}
    if verb == 'GET' and path.startswith('/api/tools/toolsets/') and path.endswith('/models'):
        name = unquote(path[len('/api/tools/toolsets/'):-len('/models')])
        provider = query.get('provider', '')
        with LOCK:
            STATE['toolset_model_reads'].append({'profile': profile, 'name': name, 'provider': provider})
            if TOOLSET_FIXTURE.get('models_fail'):
                return 500, {'detail': 'models failed'}
            answer = (TOOLSET_MODELS.get(profile) or {}).get(name)
            if not answer:
                return 404, {'detail': 'No models for this toolset'}
            answer = copy.deepcopy(answer)
            current = (TOOLSET_MODEL_CURRENT.get(profile) or {}).get(name)
            if current:
                answer['current'] = current
            return 200, answer
    if verb == 'PUT' and path.startswith('/api/tools/toolsets/') and path.endswith('/model'):
        name = unquote(path[len('/api/tools/toolsets/'):-len('/model')])
        model = body.get('model') or ''
        provider = body.get('provider') or ''
        with LOCK:
            STATE['toolset_model_writes'].append({'profile': profile, 'name': name, 'model': model, 'provider': provider})
            TOOLSET_MODEL_CURRENT.setdefault(profile, {})[name] = model
        return 200, {'ok': True, 'name': name, 'model': model, 'provider': provider}
    if verb == 'GET' and path == '/api/tools/terminal/backends':
        with LOCK:
            if TOOLSET_FIXTURE.get('terminal_fail'):
                return 500, {'detail': 'terminal failed'}
            backends = copy.deepcopy(TERMINAL_FIXTURE.get('backends') or [])
            active = TERMINAL_FIXTURE.get('active') or 'local'
            for row in backends:
                row['active'] = row.get('name') == active
                row.setdefault('status', 'ready')
            return 200, {'active': active, 'backends': backends}
    if verb == 'PUT' and path == '/api/tools/terminal/backend':
        backend = body.get('backend') or ''
        with LOCK:
            STATE['terminal_writes'].append({'profile': profile, 'backend': backend})
            TERMINAL_FIXTURE['active'] = backend
        return 200, {'ok': True, 'backend': backend}
    return 404, {'detail': 'Not found'}


# Settings › Subagents: each profile's delegation backend and the Advanced Delegation plugin's routes.
ROUTING = {}                # profile → {'backend', 'model_map', 'profile_routes'}
DELEGATION_PLUGIN = {'loaded': True}   # POST /__fixture/routing {plugin: false} unloads it


def delegation_of(profile):
    return ROUTING.setdefault(profile, {
        'backend': 'default',
        'model_map': {'options': [
            {'name': 'fast', 'description': 'Quick lookups and small edits', 'provider': 'anthropic', 'model': 'claude-haiku-4-5'},
            {'name': 'deep', 'description': 'Hard reasoning and long plans', 'provider': 'anthropic', 'model': 'claude-sonnet-5',
             'reasoning_effort': 'high', 'api_key': 'sk-d…9876', 'request_overrides': {'temperature': 0.2},
             'fallback_providers': [{'provider': 'openai-codex', 'model': 'gpt-5.5'}]}],
            'default': 'fast'},
        'profile_routes': {'profiles': [], 'default': None}})


def delegation_routing(profile):
    state = delegation_of(profile)
    loaded = DELEGATION_PLUGIN['loaded']
    why = '' if loaded else 'The advanced-delegation plugin is not enabled.'
    backends = [{'name': 'default', 'label': 'Default', 'description': '', 'available': True, 'builtin': True},
                {'name': 'model_map', 'label': 'Model routes', 'available': loaded, 'reason': why, 'builtin': False},
                {'name': 'profile_routes', 'label': 'Profile routes', 'available': loaded, 'reason': why, 'builtin': False}]
    blocked = None
    if state['backend'] != 'default' and not loaded:
        blocked = f"Delegation backend '{state['backend']}' is not registered."
    return {'configured': state['backend'], 'blocked_reason': blocked, 'backends': backends,
            'model_map': state['model_map'], 'profile_routes': state['profile_routes'], 'profiles': profile_names()}


def delegation_rest(verb, path, profile, body):
    state = delegation_of(profile)
    if path == '/api/delegation/routing' and verb == 'GET':
        return 200, delegation_routing(profile)
    if verb != 'PUT':
        return 404, {'detail': 'Not found'}
    STATE['delegation_writes'].append({'path': path, 'profile': profile, 'body': body})
    if path == '/api/delegation/backend':
        backend = (body.get('backend') or '').strip().lower() or 'default'
        if backend not in ('default', 'model_map', 'profile_routes'):
            return 400, {'detail': f'Unknown delegation backend: {backend}'}
        if backend != 'default' and not DELEGATION_PLUGIN['loaded']:
            return 200, {'ok': False, 'error': 'Install and enable advanced-delegation first.'}
        state['backend'] = backend
        return 200, {'ok': True, 'backend': backend}
    if path == '/api/delegation/backends/model_map':
        stored = {row['name']: row for row in state['model_map']['options']}
        options, seen = [], set()
        for row in body.get('options') or []:
            name = (row.get('name') or '').strip()
            if not name or ' ' in name or name in seen:
                return 400, {'detail': f'Bad route name: {name!r}'}
            seen.add(name)
            row = dict(row)
            old = stored.get(row.pop('original_name', None) or name)
            if old and '…' in (row.get('api_key') or '') and old.get('api_key'):
                row['api_key'] = old['api_key']   # a preview comes back: keep the key
            options.append(row)
        default = body.get('default')
        state['model_map'] = {'options': options, 'default': default if default in seen else None}
        return 200, {'ok': True, 'model_map': state['model_map']}
    if path == '/api/delegation/backends/profile_routes':
        known = set(profile_names())
        rows = []
        for row in body.get('profiles') or []:
            if row.get('name') not in known:
                return 400, {'detail': f"Unknown profile: {row.get('name')}"}
            rows.append({k: v for k, v in row.items() if k in ('name', 'description')})
        names = {row['name'] for row in rows}
        default = body.get('default')
        state['profile_routes'] = {'profiles': rows, 'default': default if default in names else None}
        return 200, {'ok': True, 'profile_routes': state['profile_routes']}
    return 404, {'detail': 'Not found'}


# Settings › Passwords: the vault's items (metadata only) and the password managers.
VAULT = [{'id': 'v1', 'kind': 'login', 'label': 'My Bank', 'origin': 'https://bank.example', 'identifier': 'ana@example.com',
          'identifier_type': 'email', 'backend': 'local', 'revision': 1},
         {'id': 'v2', 'kind': 'address', 'label': 'Home', 'origin': 'https://shop.example', 'backend': 'local', 'revision': 1}]
VAULT_SOURCES = [{'name': 'local', 'display_name': 'Hermes vault', 'enabled': True, 'needs_unlock': False, 'unlocked': True, 'installed': True},
                 {'name': 'bitwarden', 'display_name': 'Bitwarden', 'enabled': True, 'needs_unlock': True, 'unlocked': False, 'installed': True}]
VAULT_MASTER = 'open sesame'


def vault_rpc(method, params):
    """vault.* as Settings › Passwords uses them. A secret is checked, then dropped: only metadata is kept."""
    STATE['vault_calls'].append({'method': method, 'params': {k: ('<secret>' if k in ('secret', 'password') else v) for k, v in params.items()}})
    if method == 'vault.list':
        return {'items': VAULT}
    if method == 'vault.sources':
        return {'sources': VAULT_SOURCES}
    if method == 'vault.add':
        kind, secret = params.get('kind'), params.get('secret') or {}
        if kind not in ('login', 'payment', 'address'):
            raise RpcError(4002, 'kind must be login, payment or address')
        if kind == 'login' and not secret.get('password'):
            raise RpcError(4002, 'a login needs a password')
        ident = f'v{len(VAULT) + 10}'
        row = {'id': ident, 'kind': kind, 'label': params.get('label') or ident, 'origin': params.get('origin'), 'backend': 'local', 'revision': 1}
        if kind == 'login':
            row['identifier'] = secret.get('identifier')
        VAULT.append(row)
        STATE['vault_secrets'].append(sorted(secret))
        return {'id': ident}
    if method == 'vault.remove':
        before = len(VAULT)
        VAULT[:] = [row for row in VAULT if row['id'] != params.get('id')]
        return {'removed': len(VAULT) != before}
    source = next((s for s in VAULT_SOURCES if s['name'] == params.get('name')), None)
    if source is None:
        raise RpcError(4004, f"no password manager named {params.get('name')}")
    if method == 'vault.source.set':
        source['enabled'] = bool(params.get('enabled'))
        if not source['enabled']:
            source['unlocked'] = False
        return {'name': source['name'], 'enabled': source['enabled']}
    if method == 'vault.unlock':
        if params.get('password') != VAULT_MASTER:
            raise RpcError(4003, 'Bitwarden refused that master password.')
        source['unlocked'] = True
        return {'name': source['name'], 'unlocked': True}
    if method == 'vault.lock':
        source['unlocked'] = False
        return {'locked': True}
    raise RpcError(-32601, f'unknown method {method}')


# Status & Maintenance: config.yaml's startup issues, by profile (POST /__fixture/config-issues {profile: [...]}).
CONFIG_ISSUES = {}


def is_delegation_path(path):
    return path.startswith('/api/delegation/')


def is_providers_path(path):
    return path in ('/api/env', '/api/env/reveal') or path.startswith('/api/providers/oauth') or path.startswith('/api/providers/custom-endpoints')


class RpcError(Exception):
    def __init__(self, code, message, data=None):
        super().__init__(message)
        self.code = code
        self.data = data
SERIAL = threading.Lock()     # one turn at a time


class Entry:
    def __init__(self):
        self.request_id = uuid.uuid4().hex
        self.srq = 'srq-' + uuid.uuid4().hex[:12]
        self.choice = None
        self.done = threading.Event()

    def params(self):
        return {'session_id': SESSION, 'request_id': self.request_id, 'command': 'rm -rf build/',
                'description': 'recursive delete', 'pattern_key': 'recursive delete', 'allow_permanent': False,
                'allow_session': False, 'smart_denied': True, 'choices': ['once', 'deny'], 'tool_name': 'terminal'}


class Ask:
    """A question or prompt the turn waits on. Settled once, by a response frame, the last lock, or the fixture."""
    def __init__(self, method, params):
        self.srq = 'srq-' + uuid.uuid4().hex[:12]
        self.method = method
        self.params = dict(params, session_id=SESSION)
        self.locks = {}
        self.outcome = None
        self.done = threading.Event()

    def snapshot(self):
        params = dict(self.params)
        if self.method == 'clarify' and self.locks:
            params['answers'] = dict(self.locks)
        return {'id': self.srq, 'method': self.method, 'params': params}


QUESTIONS = [{'qid': 'q0', 'question': 'Which branch should I deploy?', 'choices': ['main (Recommended)', 'staging'],
              'multi_select': False},
             {'qid': 'q1', 'question': 'Anything to skip?', 'choices': ['Tests', 'Lint', 'Docs'], 'multi_select': True},
             {'qid': 'q2', 'question': 'What should the release be called?', 'choices': None, 'multi_select': False}]
PROMPTS = [('verify code', 'vault.code', {'site': 'Example Shop', 'hint': 'texted'}),
           ('save login', 'vault.save_login', {'origin': 'https://shop.example.com', 'site': 'Example Shop'}),
           ('unlock', 'vault.unlock_prompt', {'backend': 'bitwarden', 'display_name': 'Bitwarden'}),
           ('secret', 'secret', {'env_var': 'GITHUB_TOKEN', 'prompt': 'Paste a GitHub token'}),
           ('sudo', 'sudo', {'command': 'apt update'})]


def settle_ask(ask, outcome, how):
    with LOCK:
        if ask.done.is_set():
            return False
        ask.outcome = outcome
        ASKS.pop(ask.srq, None)
        STATE['settled'].append({'id': ask.srq, 'method': ask.method, 'outcome': outcome, 'via': how})
    ask.done.set()
    return True


def ask(method, params, wait=30):
    entry = Ask(method, params)
    with LOCK:
        ASKS[entry.srq] = entry
        STATE['asked'].append({'id': entry.srq, 'method': method})
    broadcast({'jsonrpc': '2.0', 'id': entry.srq, 'method': method, 'params': entry.params})
    if not entry.done.wait(wait) and settle_ask(entry, None, 'timeout'):
        emit('request.cancel', {'id': entry.srq, 'method': method, 'reason': 'timeout'})
    return entry.outcome


def open_requests():
    with LOCK:
        approvals = [{'id': e.srq, 'method': 'approval', 'params': e.params()} for e in QUEUE.values()]
        return approvals + [a.snapshot() for a in ASKS.values()]


class Socket:
    def __init__(self, connection):
        self.connection = connection
        self.lock = threading.Lock()
        self.advertised = False

    def send(self, payload):
        body = json.dumps(payload).encode()
        if len(body) < 126:
            header = bytes([0x81, len(body)])
        elif len(body) < 65536:
            header = bytes([0x81, 126]) + struct.pack('>H', len(body))
        else:
            header = bytes([0x81, 127]) + struct.pack('>Q', len(body))
        with self.lock:
            self.connection.sendall(header + body)


def broadcast(payload):
    with LOCK:
        live = list(SOCKETS)
    for sock in live:
        try:
            sock.send(payload)
        except OSError:
            pass


def emit(kind, payload=None, chat=None):
    runtime = CHATS[chat]['runtime'] if chat else SESSION
    broadcast({'jsonrpc': '2.0', 'method': 'event', 'params': {'type': kind, 'session_id': runtime, 'payload': payload or {}}})


THREAD = {'delay': 0.03, 'answer': None}   # how a thread's turn answers (POST /__fixture/thread)


def thread_turn(stored, text):
    # A turn in a chat that isn't the open one, such as a thread beside the bot's chat: it runs alongside
    # whatever the open chat is doing, as Hermes runs each session's turn on its own.
    time.sleep(0.05)
    answer = THREAD['answer'] or f'In this thread: {text}'
    emit('message.start', chat=stored)
    for at in range(0, len(answer), 8):
        time.sleep(THREAD['delay'])
        emit('message.delta', {'text': answer[at:at + 8]}, chat=stored)
    store('assistant', answer, chat=stored)
    emit('message.complete', {'text': answer}, chat=stored)


# Group chats Hermes runs on its gateway (groups.*), as Hermes Desktop 0.23 makes every new one. Each room keeps an
# append-only log of events with a seq; a send runs one round, each member answering in turn after GROUPS['delay'].
# POST /__fixture/groups sets GROUPS (on: false answers -32601 to every groups.* call, like an older Hermes; driver:
# false says no room driver runs; approval: a profile that asks to run a command on its turn and waits for
# groups.approve; bound: a round ends at the room's limit, paused until groups.continue) and seeds rooms: {"rooms": [{"room_id", "owner", "name", "members": [profile, …],
# "messages": [[profile or "you", text], …]}]}.
GROUPS = {'on': True, 'driver': True, 'delay': 0.05, 'answer': None, 'fail': None, 'approval': None, 'bound': False}
ROOMS = {}       # room_id -> room
ROOM_SEQ = [0]


def room_member(profile):
    return {'member_id': profile, 'profile': profile, 'handle': 'hermes' if profile == 'default' else profile,
            'display_name': 'Hermes' if profile == 'default' else profile.title(),
            'target': {'kind': 'local', 'profile': profile}}


def room_json(room):
    return {'room_id': room['room_id'], 'name': room['name'], 'members': room['members'],
            'latest_seq': room['events'][-1]['seq'] if room['events'] else 0, 'revision': room['revision'],
            'created_at': room['created_at']}


def room_event(room, kind, payload=None, actor=None, event_id=None):
    ROOM_SEQ[0] += 1
    room['events'].append({'seq': ROOM_SEQ[0], 'kind': kind, 'event_id': event_id or 'ev-%d' % ROOM_SEQ[0],
                           'created_at': time.time(), 'payload': payload or {}, 'actor': actor or {}})


def room_changed(room_id):
    broadcast({'jsonrpc': '2.0', 'method': 'event', 'params': {'type': 'groups.changed', 'session_id': '',
                                                               'payload': {'room_ids': [room_id],
                                                                           'broadcast_id': 'b-%f' % time.time()}}})


def make_room(room_id, owner, name, members):
    room = {'room_id': room_id, 'owner': owner, 'name': name, 'members': members, 'events': [], 'revision': 1,
            'created_at': time.time(), 'working': None, 'cancel': threading.Event(), 'disbanded': False,
            'pending': None, 'answered': threading.Event(), 'choice': None, 'paused': None,
            'context': {'purpose': '', 'notes': '', 'routing': 'everyone', 'lead_member_id': ''}}
    ROOMS[room_id] = room
    return room


def room_round(room, text, thread, discussion=None):
    # One round: every member answers in turn, unless Stop came first. Each round has its own Stop, so a round
    # stopped while it waits can't wake up and answer inside the next one.
    cancel = threading.Event()
    with LOCK:
        room['cancel'] = cancel
    for member in list(room['members']):
        with LOCK:
            room['working'] = member['member_id']
        time.sleep(GROUPS['delay'])
        if cancel.is_set():
            break
        if GROUPS['approval'] == member['profile']:
            with LOCK:
                ROOM_SEQ[0] += 1
                room['answered'].clear()
                room['pending'] = {'kind': 'approval', 'member_id': member['member_id'], 'task_id': 'task-%d' % ROOM_SEQ[0],
                                   'execution_generation': 1,
                                   'approval': {'request_id': 'req-%d' % ROOM_SEQ[0], 'command': 'git push origin main',
                                                'description': 'Push the release', 'choices': ['once', 'deny']}}
            room_changed(room['room_id'])
            room['answered'].wait(30)
            if cancel.is_set():
                break
            with LOCK:
                room['pending'] = None
                ran = room['choice'] == 'once'
                room_event(room, 'message.member', {'text': 'Pushed it.' if ran else 'I left it alone.', 'thread_id': thread,
                                                    'member_id': member['member_id']},
                           {'id': member['member_id'], 'profile': member['profile']})
                room_event(room, 'turn.settled', {'member_id': member['member_id'], 'thread_id': thread})
            room_changed(room['room_id'])
            continue
        with LOCK:
            if GROUPS['fail'] == member['profile']:
                room_event(room, 'turn.failed', {'member_id': member['member_id'], 'reason': 'member_offline',
                                                 'thread_id': thread})
            else:
                answer = GROUPS['answer'] or f'{member["display_name"]} heard: {text}'
                room_event(room, 'message.member', {'text': answer, 'thread_id': thread, 'member_id': member['member_id']},
                           {'id': member['member_id'], 'profile': member['profile']})
                room_event(room, 'turn.settled', {'member_id': member['member_id'], 'thread_id': thread})
        room_changed(room['room_id'])
    with LOCK:
        if room['cancel'] is not cancel:
            return  # stopped, and a newer round owns the room now
        room['working'] = None
        if GROUPS['bound'] and not cancel.is_set():
            room['paused'] = discussion or 'disc-%d' % ROOM_SEQ[0]
            room_event(room, 'room.activity', {'status': 'bounded', 'thread_id': thread, 'discussion_event_id': room['paused']})
        else:
            room_event(room, 'room.activity', {'status': 'settled', 'thread_id': thread})
    room_changed(room['room_id'])


def groups_rpc(method, params):
    if not GROUPS['on']:
        raise LookupError(method)
    with LOCK:
        STATE['group_calls'].append({'method': method, 'params': params})
    if method == 'groups.capabilities':
        profiles = ['default'] + sorted(set(BOTS) - {'__fail_configure'})
        return {'driver': GROUPS['driver'], 'methods': ['groups.create', 'groups.send', 'groups.log', 'groups.state',
                                                        'groups.stop', 'groups.rename', 'groups.disband', 'groups.list'],
                'seatable_profiles': profiles}
    if method == 'groups.list':
        with LOCK:
            return {'rooms': [room_json(r) for r in ROOMS.values() if r['owner'] == params.get('profile') and not r['disbanded']]}
    if method == 'groups.create':
        members = params.get('members') or []
        if not 2 <= len(members) <= 6 or not params.get('room_id') or not params.get('name'):
            raise RpcError(4000, 'invalid_params')
        with LOCK:
            room = ROOMS.get(params['room_id']) or make_room(params['room_id'], params['profile'], params['name'],
                                                            [room_member(m['profile']) for m in members])
            answer = {'room': room_json(room)}
        room_changed(room['room_id'])
        return answer
    with LOCK:
        room = ROOMS.get(params.get('room_id'))
        if room is None or room['disbanded'] or room['owner'] != params.get('profile'):
            raise RpcError(4404, 'not_found')
    if method == 'groups.log':
        since = int(params.get('since_seq') or 0)
        limit = int(params.get('limit') or 200)
        with LOCK:
            events = [e for e in room['events'] if e['seq'] > since]
            page = events[:limit]
            latest = room['events'][-1]['seq'] if room['events'] else 0
        cursor = page[-1]['seq'] if page else since
        return {'events': page, 'cursor': cursor, 'latest_seq': latest, 'has_more': len(events) > limit,
                'authority': {'epoch': 1}}
    if method == 'groups.state':
        with LOCK:
            working = room['working']
            return {'room': room_json(room), 'change_events': True, 'context': dict(room['context']),
                    'driver_status': {'working': working is not None,
                                      'pending_actions': [room['pending']] if room['pending'] else [],
                                      'member_activity': [{'member_id': working, 'status': 'running'}] if working else []}}
    if method == 'groups.send':
        payload = params.get('payload') or {}
        text = payload.get('text') or ''
        thread = payload.get('thread_id') or params['event_id']
        with LOCK:
            room_event(room, 'message.user', {'text': text, 'thread_id': thread}, {'id': 'user'},
                       'user:' + auth.hashlib.sha256(params['event_id'].strip().encode()).hexdigest())
            room['working'] = room['members'][0]['member_id']
        room_changed(room['room_id'])
        threading.Thread(target=room_round, args=(room, text, thread), daemon=True).start()
        return {'accepted': True}
    if method == 'groups.stop':
        room['cancel'].set()
        room['answered'].set()
        with LOCK:
            room['working'] = None
            room['pending'] = None
            room['paused'] = None
            room_event(room, 'room.stop_requested', {})
        room_changed(room['room_id'])
        return {'stopped': True}
    if method == 'groups.approve':
        with LOCK:
            pending = room['pending']
            if (pending is None or params.get('request_id') != pending['approval']['request_id']
                    or params.get('task_id') != pending['task_id'] or params.get('choice') not in ('once', 'deny')):
                raise RpcError(4409, 'stale_approval')
            room['choice'] = params['choice']
        room['answered'].set()
        return {'ok': True}
    if method == 'groups.continue':
        with LOCK:
            if not room['paused'] or params.get('discussion_event_id') != room['paused']:
                raise RpcError(4409, 'not_paused')
            discussion = room['paused']
            room['paused'] = None
            room_event(room, 'room.continued', {'discussion_event_id': discussion})
            room['working'] = room['members'][0]['member_id']
        room_changed(room['room_id'])
        threading.Thread(target=room_round, args=(room, 'go on', None, discussion), daemon=True).start()
        return {'ok': True}
    if method == 'groups.context':
        notes = params.get('notes') or ''
        if len(notes.encode()) > 4096:
            raise RpcError(4000, 'invalid_params')
        with LOCK:
            room['context'].update({'purpose': params.get('purpose') or '', 'notes': notes})
            room_event(room, 'room.context_set', dict(room['context']))
            answer = {'context': dict(room['context'])}
        room_changed(room['room_id'])
        return answer
    if method == 'groups.rename':
        with LOCK:
            room['name'] = params['name']
            room['revision'] += 1
            room_event(room, 'room.renamed', {'name': params['name']})
            answer = {'room': room_json(room)}
        room_changed(room['room_id'])
        return answer
    if method == 'groups.disband':
        with LOCK:
            room['disbanded'] = True
            room_event(room, 'room.disbanded', {})
        room_changed(room['room_id'])
        return {'ok': True}
    raise LookupError(method)


# HQ 2's GBrain add-on (hermes-hq-gbrain): 404 until POST /__fixture/gbrain turns it on. It seeds {"on", "status":
# {...the /status answer...}, "pages": [...], "facts": [...], "details": {slug: page answer}}, and "refuse_save" makes
# a save answer ok false. Every call lands in STATE['gbrain_calls'] as {verb, path, query, body}.
GBRAIN = {'on': False, 'status': {}, 'pages': [], 'facts': [], 'details': {}, 'refuse_save': False}


def gbrain_rest(verb, path, query, body=None):
    if not GBRAIN['on']:
        return 404, {'detail': 'Not Found'}
    rest = path[len('/api/plugins/hermes-hq-gbrain'):]
    STATE['gbrain_calls'].append({'verb': verb, 'path': rest, 'query': query, 'body': body})
    if verb == 'GET' and rest == '/status':
        return 200, dict({'ok': True}, **GBRAIN['status'])
    if verb == 'GET' and rest == '/pages':
        return 200, {'ok': True, 'pages': GBRAIN['pages']}
    if verb == 'GET' and rest == '/search':
        words = (query.get('q') or '').lower()
        return 200, {'ok': True, 'results': [p for p in GBRAIN['pages']
                                             if words in (p.get('title', '') + ' ' + p.get('snippet', '')).lower()]}
    if verb == 'GET' and rest == '/ask':
        words = (query.get('q') or '').lower()
        hits = lambda text: any(w in text.lower() for w in words.split())
        return 200, {'ok': True, 'results': [p for p in GBRAIN['pages'] + GBRAIN.get('ask_extra', [])
                                             if hits(p.get('title', '') + ' ' + p.get('snippet', ''))],
                     'facts': [f for f in GBRAIN['facts'] if hits(f.get('fact', ''))]}
    if verb == 'GET' and rest == '/facts':
        words = (query.get('q') or '').lower()
        return 200, {'ok': True, 'facts': [f for f in GBRAIN['facts'] if words in f.get('fact', '').lower()]}
    if verb == 'GET' and rest.startswith('/pages/'):
        slug = unquote(rest[len('/pages/'):])
        page = GBRAIN['details'].get(slug)
        return (200, dict({'ok': True}, **page)) if page else (404, {'detail': 'Page not found'})
    if verb == 'PATCH' and rest == '/settings':
        GBRAIN['status'].setdefault('settings', {})['auto_recall'] = bool((body or {}).get('auto_recall'))
        return 200, {'ok': True, 'settings': GBRAIN['status']['settings']}
    if verb == 'POST' and rest == '/facts':
        if GBRAIN['refuse_save']:
            return 200, {'ok': False}
        fact = {'id': len(GBRAIN['facts']) + 1, 'fact': body.get('fact'), 'visibility': body.get('visibility'),
                'provenance': body.get('provenance'), 'source_id': 'default', 'kind': 'fact',
                'created_at': '2026-12-31T10:00:00Z'}
        GBRAIN['facts'].insert(0, fact)
        return 200, {'ok': True, 'fact': fact}
    if verb == 'PATCH' and rest.startswith('/facts/'):
        for f in GBRAIN['facts']:
            if str(f.get('id')) == rest[len('/facts/'):]:
                f['fact'] = body.get('fact')
                return 200, {'ok': True, 'fact': f}
        return 404, {'detail': 'Fact not found'}
    return 404, {'detail': 'Not Found'}


# Kanban, as the plugin's REST routes keep it under /api/plugins/kanban/ (404 until POST /__fixture/kanban turns it
# on). Boards hold tasks; the board answer groups them into the workflow's columns, and "slow_boards" holds
# the next boards read open once (a read that lands after an edit). POST /__fixture/kanban seeds
# {"on", "boards": {slug: {"name", "tasks": [...]}}, "current", "default_assignee", "resolved_default_assignee",
# "refuse": {"<task id>": [status, detail]}, "warning"}. Tasks may carry "_attachments"; "files" seeds attachment bytes
# (base64 by id), "estimate"/"estimate_fail" answer Estimate Effort, and "attachment_max_mb" limits an upload.
KANBAN = {'on': False, 'boards': {}, 'current': 'default', 'default_assignee': '', 'resolved_default_assignee': 'default',
          'slow_boards': 0,
          'refuse': {}, 'warning': None}
KANBAN_FILES = {}   # attachment id -> bytes (POST /__fixture/kanban {"files": {id: base64}}, or an upload)
KANBAN_COLUMNS = ['triage', 'todo', 'scheduled', 'ready', 'running', 'blocked', 'review', 'done']


def kanban_public(task):
    return {k: v for k, v in task.items() if not k.startswith('_')}


def kanban_board(query):
    slug = query.get('board') or KANBAN['current']
    return slug, KANBAN['boards'].setdefault(slug, {'name': slug, 'tasks': []})


def kanban_rest(verb, path, query, body=None, fields=None):
    if not KANBAN['on']:
        return 404, {'detail': 'Not Found'}
    rest = path[len('/api/plugins/kanban/'):]
    if verb == 'GET' and rest == 'boards':
        # POST /__fixture/kanban {"slow_boards": SECONDS} holds the next boards read open once, off the
        # lock, so a test can make one land after an edit it was issued before.
        with LOCK:
            STATE['kanban_calls'].append({'verb': verb, 'path': rest, 'board': query.get('board', ''), 'body': body})
            answer = {'boards': [{'slug': slug, 'name': b.get('name', slug), 'is_current': slug == KANBAN['current'],
                                  'total': len([t for t in b['tasks'] if t['status'] != 'archived'])}
                                 for slug, b in KANBAN['boards'].items()], 'current': KANBAN['current']}
            slow, KANBAN['slow_boards'] = KANBAN.get('slow_boards') or 0, 0
        time.sleep(slow)
        return 200, answer
    with LOCK:
        STATE['kanban_calls'].append({'verb': verb, 'path': rest, 'board': query.get('board', ''), 'body': body,
                                      'fields': sorted(fields.keys()) if fields is not None else None})
        if verb == 'GET' and rest == 'profiles':
            return 200, {'profiles': [{'name': 'default', 'is_default': True}, {'name': 'deploys', 'is_default': False}]}
        if verb == 'GET' and rest == 'orchestration':
            return 200, {'default_assignee': KANBAN['default_assignee'],
                         'resolved_default_assignee': KANBAN['resolved_default_assignee']}
        if rest == 'dispatch':
            return 200, {'spawned': []}
        if rest.startswith('boards/'):
            slug = rest[len('boards/'):]
            if slug not in KANBAN['boards']:
                return 404, {'detail': 'Board not found'}
            if verb == 'PATCH':
                KANBAN['boards'][slug]['name'] = ((body or {}).get('name') or '').strip() or KANBAN['boards'][slug]['name']
                return 200, {'ok': True, 'slug': slug}
            if verb == 'DELETE':
                if slug == 'default':
                    return 400, {'detail': 'The default board cannot be deleted'}
                del KANBAN['boards'][slug]
                if KANBAN['current'] == slug:
                    KANBAN['current'] = 'default'
                return 200, {'ok': True, 'archived': True}
        slug, board = kanban_board(query)
        if verb == 'GET' and rest == 'board':
            columns = []
            for name in KANBAN_COLUMNS:
                tasks = [kanban_public(t) for t in board['tasks'] if t['status'] == name]
                if name == 'done':
                    tasks.sort(key=lambda t: -(t.get('completed_at') or 0))
                columns.append({'name': name, 'tasks': tasks})
            return 200, {'columns': columns, 'tenants': [], 'assignees': ['default', 'deploys'], 'latest_event_id': 1,
                         'now': int(time.time())}
        if verb == 'POST' and rest == 'tasks':
            body = body or {}
            if not (body.get('title') or '').strip():
                return 400, {'detail': 'title is required'}
            ROOM_SEQ[0] += 1
            task = {'id': 't_new%d' % ROOM_SEQ[0], 'title': body['title'], 'body': body.get('body'),
                    'assignee': body.get('assignee'), 'priority': body.get('priority', 0),
                    'status': 'triage' if body.get('triage') else 'todo', 'created_at': int(time.time()), 'comment_count': 0}
            board['tasks'].append(task)
            answer = {'task': kanban_public(task)}
            if KANBAN['warning']:
                answer['warning'] = KANBAN['warning']
            return 200, answer
        if not rest.startswith('tasks/'):
            return 404, {'detail': 'Not Found'}
        parts = rest.split('/')
        task = next((t for t in board['tasks'] if t['id'] == parts[1]), None)
        if task is None:
            return 404, {'detail': 'Task not found'}
        if parts[1] in KANBAN['refuse']:
            code, detail = KANBAN['refuse'][parts[1]]
            return code, {'detail': detail}
        if verb == 'GET' and len(parts) == 2:
            # Seeded "_comments", "_events", "_runs" and "_parents" (ids) come back as the plugin's detail.
            parents = task.get('_parents', [])
            children = [t['id'] for t in board['tasks'] if task['id'] in t.get('_parents', [])]
            linked = [{'id': t['id'], 'title': t['title'], 'status': t['status']}
                      for t in board['tasks'] if t['id'] in parents or t['id'] in children]
            return 200, {'task': dict(kanban_public(task), diagnostics=task.get('_diagnostics', [])), 'comments': task.get('_comments', []),
                         'events': task.get('_events', []), 'attachments': list(task.get('_attachments', [])),
                         'runs': task.get('_runs', []),
                         'links': {'parents': parents, 'children': children}, 'link_tasks': linked, 'child_results': []}
        if verb == 'GET' and parts[2:] == ['log']:
            content = task.get('_log', '')
            tail = int(query.get('tail') or 16384)
            return 200, {'task_id': task['id'], 'path': '/tmp/%s.log' % task['id'], 'exists': bool(content),
                         'size_bytes': len(content), 'content': content[-tail:], 'truncated': len(content) > tail}
        if verb == 'POST' and parts[2:] == ['comments']:
            text = ((body or {}).get('body') or '').strip()
            if not text:
                return 400, {'detail': 'comment body is required'}
            ROOM_SEQ[0] += 1
            task.setdefault('_comments', []).append({'id': ROOM_SEQ[0], 'author': (body or {}).get('author') or 'desktop',
                                                    'body': text, 'created_at': int(time.time())})
            task.setdefault('_events', []).append({'id': ROOM_SEQ[0], 'kind': 'commented',
                                                  'payload': {'author': (body or {}).get('author') or 'desktop'},
                                                  'created_at': int(time.time())})
            task['comment_count'] = len(task['_comments'])
            return 200, {'ok': True}
        if verb == 'POST' and parts[2:] == ['estimate']:
            if KANBAN.get('estimate_fail'):
                return 200, {'ok': False, 'reason': KANBAN['estimate_fail']}
            return 200, KANBAN.get('estimate') or {'ok': True, 'est_tokens': 42000, 'complexity': 'M'}
        if verb == 'POST' and parts[2:] == ['attachments']:
            if not fields or 'file' not in fields:
                return 400, {'detail': 'file is required'}
            filename, data = fields['file']
            if (not filename or any(ch in filename for ch in '\r\n"\\/')
                    or any(ord(ch) < 32 for ch in filename)):
                return 400, {'detail': 'unsafe attachment filename'}
            max_mb = int(KANBAN.get('attachment_max_mb') or 25)
            if len(data) > max_mb * 1024 * 1024:
                return 413, {'detail': 'attachment exceeds %d MB limit' % max_mb}
            existing = {a['filename'] for a in task.setdefault('_attachments', [])}
            name = filename
            if '.' in name and not name.startswith('.'):
                stem, ext = name.rsplit('.', 1)
                ext = '.' + ext
            else:
                stem, ext = name, ''
            n = 1
            while name in existing:
                name = '%s (%d)%s' % (stem, n, ext)
                n += 1
            ROOM_SEQ[0] += 1
            aid = 'ka%d' % ROOM_SEQ[0]
            meta = {'id': aid, 'task_id': task['id'], 'filename': name, 'content_type': 'application/octet-stream',
                    'size': len(data), 'uploaded_by': 'dashboard',
                    'stored_path': '/tmp/kanban/%s/%s' % (task['id'], name), 'created_at': int(time.time())}
            task['_attachments'].append(meta)
            KANBAN_FILES[aid] = data
            return 200, {'attachment': dict(meta)}
        if verb == 'POST' and parts[2:] == ['reclaim']:
            if task['status'] != 'running':
                return 409, {'detail': 'cannot reclaim %s: not in a claimable state' % task['id']}
            task['status'] = 'ready'
            return 200, {'ok': True}
        if verb == 'PATCH' and len(parts) == 2:
            body = body or {}
            if body.get('status') == 'running':
                return 400, {'detail': "Cannot set status to 'running' directly; use the dispatcher/claim path"}
            for key in ('status', 'priority', 'body', 'title'):
                if key in body:
                    task[key] = body[key]
            if body.get('status') == 'done':
                task['completed_at'] = int(time.time())
            return 200, {'task': kanban_public(task)}
        if verb == 'DELETE' and len(parts) == 2:
            board['tasks'].remove(task)
            return 200, {'deleted': True, 'task_id': task['id']}
        if verb == 'POST' and parts[2:] == ['reassign']:
            task['assignee'] = (body or {}).get('profile')
            return 200, {'ok': True, 'task_id': task['id'], 'assignee': task['assignee']}
    return 404, {'detail': 'Not Found'}


# Jobs (cron), as Hermes's REST routes keep them: GET /api/cron/jobs (?profile=all or a bot), one job, its runs,
# pause, resume, trigger (answers once the run is done) and delete. POST /__fixture/jobs seeds jobs ({"jobs": […]},
# each a gateway job record plus "runs": [run rows]) and sets CRON ({"trigger_delay": s, "trigger_status": n}).
JOBS = {}        # "<profile>|<id>" -> job record (with its runs under "_runs")
PRS = {'answers': {}, 'off': False, 'asked': 0}
# Device Access (device_access.py): what each computer shares, the requests waiting for it, and what came back.
# POST /__fixture/device {"requests": [{op, args, profile}]} queues requests for every device; it answers the state.
DEVICE = {'shares': {}, 'waiting': [], 'results': {}, 'files': {}, 'seq': 0}
CRON = {'trigger_delay': 0.05, 'trigger_status': None}

# Job templates for "Start from" (HQ's spec 3x-jobs §6.6): six of the real catalog's entries, so time, enum,
# weekdays, text and example-default slots all occur. POST /__fixture/jobs sets "blueprints" (a list, or
# "blueprints_off": true for none) and "blueprint_422" (the refusal text the next instantiate returns).
DEFAULT_BLUEPRINTS = [
    {'key': 'morning-brief', 'title': 'Morning brief', 'description': 'A short brief of your day, sent when you ask.',
     'category': 'daily', 'fields': [
         {'name': 'time', 'type': 'time', 'label': 'What time?', 'default': '08:00',
          'help': '24h local time, e.g. 08:00'},
         {'name': 'deliver', 'type': 'enum', 'label': 'Where to deliver?', 'default': 'origin',
          'options': ['origin', 'local', 'telegram']}]},
    {'key': 'custom-reminder', 'title': 'Custom reminder', 'description': 'Remind yourself about anything.',
     'category': 'daily', 'fields': [
         {'name': 'time', 'type': 'time', 'label': 'What time?', 'default': '09:00'},
         {'name': 'message', 'type': 'text', 'label': 'What should it say?', 'help': 'The reminder text'}]},
    {'key': 'habit-checkin', 'title': 'Habit check-in', 'description': 'A regular check-in on a habit.',
     'category': 'health', 'fields': [
         {'name': 'recurrence', 'type': 'weekdays', 'label': 'How often?', 'default': 'everyday',
          'options': ['everyday', 'weekdays', 'weekends']},
         {'name': 'time', 'type': 'time', 'label': 'What time?', 'default': '08:00'}]},
    {'key': 'hydration-move', 'title': 'Hydration & movement', 'description': 'Reminders to drink water and move.',
     'category': 'health', 'fields': [
         {'name': 'interval_min', 'type': 'enum', 'label': 'How often?', 'default': '30', 'options': ['30', '60']}]},
    {'key': 'learn-daily', 'title': 'Daily learning', 'description': 'A short daily lesson.', 'category': 'learning',
     'fields': [
         {'name': 'topic', 'type': 'text', 'label': 'What topic?', 'default': 'a book or a course, whichever you prefer',
          'help': 'Pick something you want to learn'}]},
    {'key': 'weekly-review', 'title': 'Weekly review', 'description': 'Review your week every week.',
     'category': 'weekly', 'fields': [
         {'name': 'day', 'type': 'weekdays', 'label': 'Which day?', 'default': 'sunday',
          'options': ['sunday', 'monday', 'friday']},
         {'name': 'deliver', 'type': 'enum', 'label': 'Where to deliver?', 'default': 'local',
          'options': ['local', 'telegram']}]},
]

def cron_blueprints():
    if CRON.get('blueprints_off'):
        return []
    if CRON.get('blueprints') is not None:
        return list(CRON['blueprints'])
    return [dict(bp) for bp in DEFAULT_BLUEPRINTS]

# Cron Inbox (Hermes v0.23.6): POST /__fixture/inbox seeds items and modes; inbox.list/inbox.read answer from here.
INBOX = {'items': [], 'unsupported': False, 'list_fail': False, 'read_fail': False, 'read_fail_ids': [],
         'list_delay': 0.0, 'read_delay': 0.0, 'unread_count': None, 'running': []}


def cron_changed():
    broadcast({'jsonrpc': '2.0', 'method': 'event', 'params': {'type': 'cron.changed', 'session_id': '', 'payload': {}}})


def job_public(job):
    return {k: v for k, v in job.items() if not k.startswith('_')}


def find_job(job_id, profile):
    for key, job in JOBS.items():
        if job['id'] == job_id and (not profile or profile == 'all' or job.get('profile', 'default') == profile):
            return job
    return None


def profile_names():
    return ['default'] + sorted(({chat['profile'] for chat in CHATS.values()} | set(BOTS)) - {'default', '__fail_configure'} - DELETED_PROFILES)


def profile_path(name):
    return '/home/hermes/.hermes' if name == 'default' else f'/home/hermes/.hermes/profiles/{name}'


def profiles_rest(verb, path, body):
    """GET /api/profiles, GET/PUT /api/profiles/<name>/soul, PATCH and DELETE /api/profiles/<name>."""
    rest = path[len('/api/profiles'):].strip('/')
    if verb == 'GET' and not rest:
        rows = []
        for name in profile_names():
            meta = DEFAULT_META if name == 'default' else BOTS.get(name, {}).get('ui_meta', {})
            title = (meta.get('hermes-bots') or {}).get('title')
            chosen = PROFILE_MODELS.get(name, {})
            row = {'name': name, 'path': profile_path(name), 'is_default': name == 'default',
                   'model': chosen.get('model', 'fixture-model'), 'provider': chosen.get('provider', 'anthropic'),
                   'has_env': True, 'skill_count': 3 if name == 'default' else 1}
            if title:
                row['bot_title'] = title
            rows.append(row)
        return 200, {'profiles': rows}
    parts = rest.split('/')
    name = unquote(parts[0])
    if name not in profile_names():
        return 404, {'detail': f"Profile '{name}' not found"}
    if len(parts) == 2 and parts[1] == 'soul':
        if verb == 'GET':
            soul = SOULS.get(name)
            return 200, {'content': soul['content'] if soul else '', 'exists': soul is not None}
        if verb == 'PUT':
            STATE['profile_writes'].append({'verb': 'PUT', 'name': name, 'body': body})
            if PROFILE_FAIL['soul']:
                return 500, {'detail': 'SOUL.md is read-only on this computer'}
            soul = SOULS.setdefault(name, {'content': '', 'rev': 0})
            soul['content'] = body.get('content', '')
            soul['rev'] += 1
            return 200, {'ok': True}
    if len(parts) == 1 and verb == 'PATCH':
        STATE['profile_writes'].append({'verb': 'PATCH', 'name': name, 'body': body})
        new = body.get('new_name') or ''
        if name == 'default':
            return 400, {'detail': 'The default profile cannot be renamed.'}
        if not PROFILE_NAME.match(new):
            return 422, {'detail': 'Invalid profile name'}
        if new in profile_names():
            return 409, {'detail': f"Profile '{new}' already exists"}
        BOTS[new] = BOTS.pop(name, {'ui_meta': {}})
        DELETED_PROFILES.discard(new)
        DELETED_PROFILES.add(name)
        for chat in CHATS.values():
            if chat['profile'] == name:
                chat['profile'] = new
        if name in SOULS:
            SOULS[new] = SOULS.pop(name)
        return 200, {'ok': True, 'name': new, 'path': profile_path(new)}
    if len(parts) == 1 and verb == 'DELETE':
        STATE['profile_writes'].append({'verb': 'DELETE', 'name': name, 'body': None})
        if name == 'default':
            return 400, {'detail': 'The default profile cannot be deleted.'}
        BOTS.pop(name, None)
        DELETED_PROFILES.add(name)
        for stored in [k for k, chat in CHATS.items() if chat['profile'] == name]:
            del CHATS[stored]
        SOULS.pop(name, None)
        return 200, {'ok': True, 'path': profile_path(name)}
    return 404, {'detail': 'Not found'}


def is_profiles_path(path):
    return path == '/api/profiles' or (path.startswith('/api/profiles/') and not path.startswith('/api/profiles/sessions'))


def cron_rest(verb, path, query, body=None):
    profile = query.get('profile') or 'default'
    with LOCK:
        STATE['cron_calls'].append({'verb': verb, 'path': path, 'profile': profile, 'body': body})
    if verb == 'GET' and path == '/api/cron/delivery-targets':
        return 200, {'targets': [{'id': 'local', 'name': 'Local (save only)', 'home_target_set': True, 'home_env_var': None},
                                 {'id': 'telegram', 'name': 'Telegram', 'home_target_set': True, 'home_env_var': None},
                                 {'id': 'slack', 'name': 'Slack', 'home_target_set': False, 'home_env_var': 'SLACK_HOME_CHANNEL'},
                                 {'id': 'inbox', 'name': 'Inbox', 'home_target_set': False, 'home_env_var': None}]}
    if verb == 'GET' and path == '/api/cron/blueprints':
        return 200, {'blueprints': cron_blueprints()}
    if verb == 'POST' and path == '/api/cron/blueprints/instantiate':
        body = body or {}
        key = body.get('blueprint') or ''
        blueprint = next((bp for bp in cron_blueprints() if bp.get('key') == key), None)
        if blueprint is None:
            return 404, {'detail': 'Unknown blueprint: %s' % key}
        if CRON.get('blueprint_422'):
            return 422, {'detail': CRON['blueprint_422']}
        values = body.get('values') or {}
        for field in blueprint.get('fields', []):
            value = str(values.get(field.get('name')) or '').strip()
            if not field.get('optional') and not value:
                return 422, {'detail': 'missing required value: %s (%s)' % (field.get('name'), field.get('label') or field.get('name'))}
            if field.get('type') == 'time' and value and not re.match(r'^([01]?\d|2[0-3]):[0-5]\d$', value):
                return 422, {'detail': "invalid time '%s' — use HH:MM (24h)" % value}
        time_value = str(values.get('time') or '09:00')
        hour, minute = (time_value.split(':') + ['0'])[:2]
        expr = '%d %d * * *' % (int(minute), int(hour))
        with LOCK:
            ROOM_SEQ[0] += 1
            job = {'id': 'new%d' % ROOM_SEQ[0], 'name': blueprint.get('title') or key,
                   'prompt': '%s from blueprint: %s' % (blueprint.get('title') or key, values),
                   'enabled': True, 'state': 'scheduled',
                   'schedule': {'kind': 'cron', 'expr': expr, 'display': expr}, 'schedule_display': expr,
                   'deliver': str(values.get('deliver') or 'local'), 'profile': profile, '_runs': []}
            JOBS[profile + '|' + job['id']] = job
            answer = job_public(job)
        cron_changed()
        return 200, answer
    if verb == 'POST' and path == '/api/cron/jobs':
        body = body or {}
        if not body.get('prompt') or not body.get('schedule'):
            return 400, {'detail': 'prompt and schedule are required'}
        if 'nonsense' in body['schedule']:
            return 400, {'detail': "Invalid schedule '%s'. Use:\n  - Interval: every 30m" % body['schedule']}
        with LOCK:
            ROOM_SEQ[0] += 1
            job = {'id': 'new%d' % ROOM_SEQ[0], 'name': body.get('name') or body['prompt'][:50], 'prompt': body['prompt'],
                   'enabled': True, 'state': 'scheduled', 'schedule': {'kind': 'cron', 'expr': body['schedule'], 'display': body['schedule']},
                   'schedule_display': body['schedule'], 'deliver': body.get('deliver') or 'local', 'profile': profile,
                   'model': body.get('model'), 'provider': body.get('provider'), '_runs': []}
            JOBS[profile + '|' + job['id']] = job
            answer = job_public(job)
        cron_changed()
        return 200, answer
    if verb == 'GET' and path == '/api/cron/jobs':
        with LOCK:
            rows = [job_public(j) for j in JOBS.values() if profile == 'all' or j.get('profile', 'default') == profile]
        return 200, rows
    parts = path[len('/api/cron/jobs/'):].split('/')
    with LOCK:
        job = find_job(parts[0], profile)
    if job is None:
        return 404, {'detail': 'Job not found'}
    action = parts[1] if len(parts) > 1 else ''
    if verb == 'GET' and not action:
        with LOCK:
            return 200, job_public(job)
    if verb == 'GET' and action == 'runs':
        with LOCK:
            return 200, {'runs': list(job.get('_runs', []))[:int(query.get('limit') or 20)], 'limit': 20}
    if verb == 'POST' and action in ('pause', 'resume'):
        with LOCK:
            job['enabled'] = action == 'resume'
            job['state'] = 'scheduled' if action == 'resume' else 'paused'
            answer = job_public(job)
        cron_changed()
        return 200, answer
    if verb == 'POST' and action == 'trigger':
        if CRON['trigger_status']:
            return CRON['trigger_status'], {'detail': 'Job is already running or was claimed by another scheduler'}
        with LOCK:
            was_paused = job.get('enabled') is False
            job['enabled'] = True   # a trigger force-resumes, as Hermes's does
            job['state'] = 'scheduled'
        cron_changed()
        time.sleep(CRON['trigger_delay'])
        with LOCK:
            stamp = time.strftime('%Y%m%d_%H%M%S', time.gmtime()) + '%03d' % (len(job.get('_runs', [])))
            run_id = f'cron_{job["id"]}_{stamp}'
            seed_chat(run_id, {'profile': job.get('profile', 'default'), 'title': job.get('name'), 'hidden': True,
                               'started': time.time(), 'last_active': time.time(),
                               'messages': [{'role': 'user', 'content': job.get('prompt') or ''},
                                            {'role': 'assistant', 'content': 'Ran it: ' + (job.get('prompt') or '')}]})
            job.setdefault('_runs', []).insert(0, {'id': run_id, 'source': 'cron', 'title': job.get('name'),
                                                   'preview': 'Ran it', 'message_count': 2, 'started_at': time.time(),
                                                   'last_active': time.time(), 'is_active': False,
                                                   'profile': job.get('profile', 'default')})
            job['last_run_at'] = time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())
            job['last_status'] = 'ok'
            STATE['triggers'].append({'id': job['id'], 'was_paused': was_paused})
            answer = job_public(job)
        cron_changed()
        return 200, answer
    if verb == 'PUT' and not action:
        updates = (body or {}).get('updates') or {}
        if not updates:
            return 400, {'detail': 'No updates'}
        with LOCK:
            for key, value in updates.items():
                if key == 'schedule':
                    job['schedule'] = {'kind': 'cron', 'expr': value, 'display': value}
                    job['schedule_display'] = value
                else:
                    job[key] = value
            answer = job_public(job)
        cron_changed()
        return 200, answer
    if verb == 'DELETE' and not action:
        with LOCK:
            for key in [k for k, j in JOBS.items() if j is job]:
                del JOBS[key]
        cron_changed()
        return 200, {'ok': True}
    return 404, {'detail': 'Not found'}


def settle(entry, choice, how):
    with LOCK:
        if entry.done.is_set():
            return 0
        entry.choice = choice
        QUEUE.pop(entry.request_id, None)
        STATE['answers'].append({'request_id': entry.request_id, 'choice': choice, 'via': how})
    entry.done.set()
    if how == 'approval.respond':
        emit('request.cancel', {'id': entry.srq, 'method': 'approval', 'reason': 'resolved'})
    return 1


def switch(stored):
    global HISTORY, SESSION, STORED
    chat = CHATS[stored]
    HISTORY, SESSION, STORED = chat['history'], chat['runtime'], stored


def chat_row(stored):
    chat = CHATS[stored]
    rows = chat['history']
    # A thread's hidden seed isn't what it's named by: its first message is.
    words = [row['content'] for row in rows if row['role'] == 'user' and isinstance(row.get('content'), str)
             and row.get('display_kind') != 'hidden']
    last = max([chat['last_active'] or 0, chat['started']] + [row.get('timestamp') or 0 for row in rows])
    return {'id': stored, 'title': chat['title'], 'preview': (words[0][:60] if words else None), 'source': 'desktop',
            'started_at': chat['started'], 'last_active': last, 'ended_at': None, 'message_count': len(rows),
            'tool_call_count': 0, 'model': MODEL['model'], 'profile': chat['profile'],
            'is_default_profile': chat['profile'] == 'default', 'archived': chat['archived'], 'pinned': chat['pinned'],
            'unread': chat['unread'], 'hidden': chat['hidden'], 'cwd': chat.get('cwd'), 'project_id': chat.get('project_id')}


def seed_chat(stored, spec):
    CHAT_SEQ[0] += 1
    chat = CHATS.get(stored) or {'runtime': f'live{CHAT_SEQ[0]:04d}', 'profile': 'default', 'title': None,
                                 'hidden': False, 'archived': False, 'pinned': False, 'unread': False,
                                 'started': 1797508800, 'last_active': None, 'history': []}
    for key in ('profile', 'title', 'hidden', 'archived', 'pinned', 'unread', 'started', 'last_active', 'cwd'):
        if key in spec:
            chat[key] = spec[key]
    if 'messages' in spec:
        chat['history'][:] = []
        for message in spec['messages']:
            ROW_SEQ[0] += 1
            chat['history'].append(dict({'id': ROW_SEQ[0], 'session_id': stored, 'timestamp': chat['last_active'] or chat['started']},
                                        **message))
    CHATS[stored] = chat


def search(query, profile):
    terms = [t.lower() for t in query.split() if t.strip()]
    results = []
    for stored, chat in CHATS.items():
        if chat['profile'] != profile or not terms:
            continue
        texts = [chat['title'] or ''] + [m['content'] for m in chat['history'] if isinstance(m.get('content'), str)]
        if not all(t in ' '.join(texts).lower() for t in terms):
            continue
        hit = next((text for text in texts[1:] if terms[0] in text.lower()), texts[0])
        at = hit.lower().find(terms[0])
        snippet = hit[:at] + '>>>' + hit[at:at + len(terms[0])] + '<<<' + hit[at + len(terms[0]):] if at >= 0 else hit
        row = chat_row(stored)
        # Hermes' search leaves nothing out: the bot's own chat and hidden ones come back too.
        results.append({'session_id': stored, 'snippet': snippet, 'title': chat['title'], 'source': 'desktop',
                        'model': MODEL['model'], 'role': 'assistant', 'session_started': chat['started'],
                        'last_active': row['last_active'], 'lineage_root': stored, 'profile': profile,
                        'preview': row['preview'], 'hidden': chat['hidden']})
    return sorted(results, key=lambda r: -(r['last_active'] or 0))


def store(role, text, chat=None, **extra):
    with LOCK:
        rows = CHATS[chat]['history'] if chat else HISTORY
        # Ids only grow, as a database's do: a rewind's removed rows never give theirs back.
        ROW_SEQ[0] = max([ROW_SEQ[0]] + [row['id'] for row in rows]) + 1
        rows.append(dict({'id': ROW_SEQ[0], 'session_id': chat or STORED, 'role': role,
                          'content': text, 'timestamp': time.time()}, **extra))


TOOLS = [('call_1', 'terminal', {'command': 'git status', 'timeout': 30}, {'stdout': 'On branch main\n', 'stderr': '', 'exit_code': 0}),
         ('call_2', 'terminal', {'command': 'npm test', 'timeout': 300}, {'stdout': '', 'stderr': '1 failing', 'exit_code': 1}),
         ('call_3', 'read_file', {'path': '/home/me/app/src/app.ts'}, {'content': 'export {}'}),
         ('call_4', 'patch', {'path': '/home/me/app/src/app.ts', 'old': 'a', 'new': 'b'}, {'success': True}),
         ('call_5', 'todo', {'todos': [{'id': '1', 'content': 'Fix the test', 'status': 'completed'}]}, {'todos': []})]
DIFF = '┊ review diff\na/src/app.ts → b/src/app.ts\n@@ -1 +1 @@\n-a\n+b'


SHOPPING = {'told': 0, 'cards': True, 'travel_told': 0, 'draft_told': 0, 'ask_told': 0}
SHOES = [
    {'title': 'Trail Runner 2', 'store': 'Example Outfitters', 'url': 'https://example.com/p/trail-runner-2', 'price': 129.99,
     'was': 159.99, 'rating': 4.6, 'reviews': 1234, 'badge': 'Best value', 'why': ['Light and grippy on wet rock'],
     'caution': ['Runs half a size small'], 'options': [{'name': 'Colour', 'value': 'Navy'}],
     'specs': [{'label': 'Weight', 'value': '280 g'}],
     'offers': [{'store': 'Other Shop', 'url': 'https://other.example/trail-runner-2', 'price': 134.0}]},
    {'title': 'Road Glide', 'store': 'Run Depot', 'url': 'https://rundepot.example/road-glide', 'price': 99.0, 'stock': 'out'},
    {'title': 'Bad link', 'store': 'Nowhere', 'url': 'http://insecure.example/x', 'price': 1},
]
ORDER = {'store': 'Example Outfitters', 'site': 'https://example.com/checkout',
         'items': [{'title': 'Trail Runner 2', 'detail': 'Navy, 10', 'qty': 1, 'price': 129.99}],
         'charges': [{'label': 'Shipping', 'amount': 0}, {'label': 'Tax', 'amount': 10.4}],
         'total': 140.39, 'currency': 'USD', 'ship_to': {'name': 'Sam', 'address': '1 Main St'},
         'pay_with': 'Visa ending 4242', 'arrives': 'Fri, Nov 20'}


FLIGHTS = {'trip': 'SFO → JFK · Fri Mar 6 · One way · 1 adult', 'note': 'The nonstop is my pick.',
           'flights': [
               {'airline': 'Example Air', 'flight_number': 'EA 412', 'origin': 'sfo', 'destination': 'jfk', 'depart_time': '08:15',
                'arrive_time': '16:45', 'duration': '5h 30m', 'stops': 0, 'price': 348, 'url': 'https://air.example/f/412',
                'badge': 'Cheapest', 'carry_on': 'Included', 'why': ['Nonstop']},
               {'airline': 'CloudJet', 'origin': 'SFO', 'destination': 'JFK', 'depart_time': '10:00', 'arrive_time': '20:10',
                'price': '412.50', 'url': 'https://cloudjet.example/b/9',
                'segments': [{'origin': 'SFO', 'destination': 'ORD'}, {'origin': 'ORD', 'destination': 'JFK'}]},
               {'airline': 'No Price Air', 'origin': 'SFO', 'destination': 'JFK', 'url': 'https://nope.example/x'}],
           'follow_ups': ['Later flights']}
HOTELS = {'location': 'Lower Manhattan', 'check_in': 'Mar 6', 'check_out': 'Mar 9', 'guests': 2,
          'hotels': [{'name': 'Harbor Inn', 'address': '1 Pier Rd', 'url': 'https://hotels.example/harbor', 'stars': 4,
                      'rating': 9, 'reviews': 812, 'price_per_night': 219, 'total_price': 657, 'cancellation': 'Free cancellation until Mar 4'}]}


def card_turn(name, args, words):
    # A shopping card is the add-on's tool call: the app draws its arguments.
    tool_id = 'call_%s_%d' % (name, int(time.time() * 1000) % 100000)
    emit('message.start')
    emit('tool.start', {'tool_id': tool_id, 'name': name, 'context': '', 'args': args})
    time.sleep(0.05)
    emit('tool.complete', {'tool_id': tool_id, 'name': name, 'args': args, 'duration_s': 0.1,
                           'result': {'products': 'shown'} if name == 'show_products' else {'order': 'waiting'}})
    emit('message.delta', {'text': words})
    RUNNING.clear()
    store('assistant', '', tool_calls=[{'id': tool_id, 'type': 'function', 'function': {'name': name, 'arguments': json.dumps(args)}}])
    store('tool', json.dumps({'ok': True}), tool_call_id=tool_id, tool_name=name)
    store('assistant', words)
    emit('message.complete', {'text': words})


def tools_turn():
    emit('message.start')
    for word in ('Checking ', 'the repo'):
        time.sleep(0.05)
        emit('reasoning.delta', {'text': word})
    time.sleep(0.1)
    emit('message.delta', {'text': 'Let me look.'})
    TURN['partial'] = 'Let me look.'
    for tool_id, name, args, result in TOOLS:
        time.sleep(0.05)
        emit('tool.start', {'tool_id': tool_id, 'name': name, 'context': args.get('command') or args.get('path', ''), 'args': args})
        time.sleep(0.05)
        complete = {'tool_id': tool_id, 'name': name, 'args': args, 'duration_s': 0.6, 'result': result}
        if name == 'patch':
            complete['inline_diff'] = DIFF
        emit('tool.complete', complete)
    time.sleep(0.05)
    emit('message.delta', {'text': '\n\nFixed it.'})
    RUNNING.clear()
    store('assistant', 'Let me look.', reasoning='Checking the repo',
          tool_calls=[{'id': t, 'type': 'function', 'function': {'name': n, 'arguments': json.dumps(a)}} for t, n, a, _ in TOOLS])
    for tool_id, name, _, result in TOOLS:
        extra = {'display_metadata': {'tool_result_metadata': {'inline_diff': DIFF}}} if name == 'patch' else {}
        store('tool', json.dumps(result), tool_call_id=tool_id, tool_name=name, **extra)
    store('assistant', 'Fixed it.')
    emit('message.complete', {'text': 'Let me look.\n\nFixed it.'})


def stopped():
    time.sleep(TURN['unwind'])   # the agent takes a moment to unwind
    RUNNING.clear()
    if TURN['partial']:
        store('assistant', TURN['partial'])
    emit('message.complete', {'text': TURN['partial'], 'status': 'interrupted'})


def reply(text):
    TURN['partial'] = ''
    if TURN['cancel'].is_set():
        stopped()
        return
    emit('message.start')
    chunks = [text[i:i + 12] for i in range(0, len(text), 12)]
    for chunk in chunks:
        time.sleep(0.03)
        if TURN['cancel'].is_set():
            stopped()
            return
        emit('message.delta', {'text': chunk})
        TURN['partial'] += chunk
    RUNNING.clear()
    store('assistant', text)
    emit('message.complete', {'text': text})


def slow_reply():
    """A long reply, a chunk at a time, that a redirect turns toward the correction it carries."""
    TURN['partial'] = ''
    emit('message.start')
    words = ('Here is a long answer that takes a while, so there is time to send more while it runs. ' * 3).split(' ')
    for word in words:
        time.sleep(0.12)
        if TURN['cancel'].is_set():
            stopped()
            return
        with LOCK:
            correction, TURN['redirect'] = TURN['redirect'], None
        if correction:
            emit('message.delta', {'text': f'Noted: {correction}.'})
            TURN['partial'] += f'\n\nNoted: {correction}.'
            # With keep_going the reply goes on after taking the correction, so a test has time while it runs.
            if not REDIRECT.get('keep_going'):
                break
            continue
        chunk = word + ' '
        emit('message.delta', {'text': chunk})
        TURN['partial'] += chunk
    RUNNING.clear()
    store('assistant', TURN['partial'])
    emit('message.complete', {'text': TURN['partial']})


def turn(text):
    with SERIAL:
        RUNNING.set()
        TURN['cancel'].clear()
        TURN['unwind'] = 1.5 if 'slow stop' in text.lower() else 0.3
        try:
            run_turn(text)
        finally:
            RUNNING.clear()
            emit('session.info', {'running': False})


def run_turn(text):
    time.sleep(0.05)
    lowered = text.lower()
    if text.startswith('[Voice chat transcript'):
        reply('NO_REPLY')   # as a bot answers a voice chat's record
        return
    if 'slow reply' in lowered:
        slow_reply()
        return
    if 'reply later' in lowered:
        time.sleep(5)   # time to switch away, for the notification check
        reply('Here is the reply you waited for.')
        return
    if 'fail please' in lowered:
        # A turn the provider ends: a word or two, then an error frame, as Hermes sends one.
        if 'later' in lowered:
            time.sleep(5)
        emit('message.start')
        emit('message.delta', {'text': 'Partly'})
        TURN['partial'] = 'Partly'
        time.sleep(0.05)
        RUNNING.clear()
        emit('error', {'message': 'The model provider is out of credits.'})
        return
    if 'use tools' in lowered:
        tools_turn()
        return
    if 'shop for shoes' in lowered:
        card_turn('show_products', {'note': 'The first fits best.', 'products': SHOES, 'follow_ups': ['Show cheaper ones']},
                  'The Trail Runner 2 is my pick.')
        return
    if 'ask before' in lowered:
        card_turn('ask_to_act', {'app': 'Slack', 'from': 'Dana Reyes', 'where': 'DM', 'quote': 'Ready to go live. Start with the pilot group?',
                                 'question': 'Start with the pilot group?', 'choices': ['Yes', 'No'], 'recommended': 0,
                                 'then': "I'll draft the reply. Nothing gets sent.",
                                 'replies': ['Yes, pilot group first.', ''], 'reply_to': {'app': 'Slack', 'to': 'Dana Reyes'}},
                  'One question first.')
        return
    if text.startswith('[Hermes HQ ask '):
        reply('Done.')
        return
    if 'draft a note' in lowered:
        card_turn('draft_message', {'app': 'Slack (Acme workspace)', 'to': '#finance', 'body': 'The invoice went out today.',
                                    'thread': [{'from': 'Dana', 'when': '9:02', 'text': 'Did the invoice go out?'}]},
                  'Your draft is ready.')
        return
    if text.startswith('[Hermes HQ draft '):
        reply('Sent it.' if ': send]' in text.split('\n')[0] else 'Okay, not sending it.')
        return
    if 'find flights' in lowered:
        card_turn('show_flights', FLIGHTS, 'Two fit.')
        return
    if 'find hotels' in lowered:
        card_turn('show_hotels', HOTELS, 'One fits.')
        return
    if text.startswith('[Hermes HQ travel '):
        reply('I will check it and confirm the total with you before paying.')
        return
    if 'shop one' in lowered:
        card_turn('show_products', {'products': SHOES[:1]}, 'This one.')
        return
    if text.startswith('[Hermes HQ shopping ') and ': buy]' in text.split('\n')[0]:
        card_turn('order_card', ORDER, 'Here is the order. Pay when you are ready.')
        return
    if text.startswith('[Hermes HQ order '):
        reply('Ordered.' if ': pay]' in text.split('\n')[0] else 'Cancelled, nothing was charged.')
        return
    if 'read the terminal' in lowered or 'set me up' in lowered:
        # A desktop pane's request, and one nobody shows: each answered with an error, or not at all.
        ask('terminal.read' if 'terminal' in lowered else 'setup_choose', {}, wait=1.5)
        reply('Done asking.')
        return
    if 'ask me' in lowered:
        outcome = ask('clarify', {'questions': QUESTIONS})
        reply('You answered: ' + json.dumps(outcome, sort_keys=True))
        return
    for word, method, params in PROMPTS:
        if word in lowered:
            outcome = ask(method, params)
            reply(f'{method} came back ' + ('empty.' if not outcome else 'with a value.'))
            return
    if 'approve' in lowered:
        if 'later' in text.lower():
            time.sleep(10)
        entry = Entry()
        with LOCK:
            QUEUE[entry.request_id] = entry
        broadcast({'jsonrpc': '2.0', 'id': entry.srq, 'method': 'approval', 'params': entry.params()})
        if not entry.done.wait(30):
            settle(entry, 'deny', 'timeout')
            emit('request.cancel', {'id': entry.srq, 'method': 'approval', 'reason': 'timeout'})
        reply('Approved once, so I ran it.' if entry.choice == 'once' else 'Denied, so I left it alone.')
    else:
        reply('Hello from the fake gateway. Lookout is streaming this reply.')


def rpc(sock, method, params):
    if method.startswith('display.'):
        return display_rpc(sock, method, params)
    if method.startswith('groups.'):
        return groups_rpc(method, params)
    if method == 'client.capabilities':
        sock.advertised = bool(params.get('server_requests'))
        with LOCK:
            STATE['capabilities'] += 1
        return {'server_requests': ['approval'], 'declines_not_shown': True}
    if method == 'gateway.ping':
        return {'ok': True}
    if method in ('provider.auth.status', 'provider.auth.refresh'):
        if set(params) - {'provider', 'profile'}:
            raise RpcError(4000, f'invalid params for {method}')
        with LOCK:
            STATE['auth_checks'].append(method)
            def health(ident):
                h = AUTH_HEALTH[ident]
                row = {'provider': ident, 'provider_label': 'ChatGPT or Codex Subscription', 'status': h['status'],
                       'cli_command': 'hermes auth add openai-codex', 'checked_at': time.time()}
                if h['status'] == 'stale':
                    row['reason'] = 'The refresh token was revoked.'
                return row
            if method == 'provider.auth.status':
                return {'providers': [health(ident) for ident in AUTH_HEALTH]}
            ident = params.get('provider') or ''
            if ident not in AUTH_HEALTH:
                raise RpcError(4040, f'unknown provider {ident}')
            if AUTH_HEALTH[ident].get('renews'):
                AUTH_HEALTH[ident]['status'] = 'healthy'
            return {'health': health(ident)}
    if method == 'profiles.list':
        session = {'id': BOT_CHAT, 'title': 'Hermes', 'profile': 'default', 'message_count': 0,
                   'started_at': 1797508800, 'last_active': 1797508800}
        return {'active': 'default', 'profiles': [{'name': 'default', 'is_active': True, 'model': 'fixture-model',
                                                   'canonical_session': session, 'sessions': [session],
                                                   'ui_meta': DEFAULT_META, 'description': DEFAULT_PROFILE['description'],
                                                   'ui_meta_revisions': dict(META_REVISIONS.get('default', {}))}]
                + [dict({'name': name, 'is_active': False, 'model': 'fixture-model',
                         'ui_meta': {'hermes-bots': {'display_name': name.title()}},
                         'ui_meta_revisions': dict(META_REVISIONS.get(name, {}))}, **BOTS.get(name, {}))
                   for name in sorted(({chat['profile'] for chat in CHATS.values()} | set(BOTS)) - {'default', '__fail_configure'} - DELETED_PROFILES)]}
    if method == 'profiles.configure':
        if set(params) - {'name', 'ui_meta', 'ui_meta_expected_revisions', 'description'} or not params.get('name'):
            raise RpcError(4063, 'name required')
        with LOCK:
            STATE['configures'].append(params)
            if BOTS.get('__fail_configure'):
                raise RpcError(5064, 'profile.yaml is read-only')
            if PROFILE_CONFIGURE.get('refuse'):
                raise RpcError(int(PROFILE_CONFIGURE.get('code', 5064)), PROFILE_CONFIGURE['refuse'])
            if PROFILE_CONFIGURE.get('applied_false'):
                return {'ok': True, 'applied': {'ui_meta': False}}
            name = params['name']
            updates = params.get('ui_meta') or {}
            # A write that names the revisions it read is refused when another device wrote since.
            revisions = META_REVISIONS.setdefault(name, {})
            for key, expected in (params.get('ui_meta_expected_revisions') or {}).items():
                if revisions.get(key, 0) != expected:
                    raise RpcError(4090, f'ui_meta {key} changed since it was read')
            for key in updates:
                revisions[key] = revisions.get(key, 0) + 1
            if name == 'default':
                for key, value in updates.items():
                    if value is None:
                        DEFAULT_META.pop(key, None)
                    else:
                        DEFAULT_META[key] = value
                if 'description' in params:
                    DEFAULT_PROFILE['description'] = params['description']
            else:
                meta = BOTS.setdefault(name, {}).setdefault('ui_meta', {})
                for key, value in updates.items():
                    if value is None:
                        meta.pop(key, None)
                    else:
                        meta[key] = value
                if 'description' in params:
                    BOTS[name]['description'] = params['description']
        applied = {'ui_meta': True}
        if 'description' in params:
            applied['description'] = True
        return {'ok': True, 'applied': applied}
    if method == 'profiles.create':
        if set(params) - {'name', 'description', 'clone_from', 'no_skills', 'share_auth', 'soul'}:
            raise RpcError(4000, 'invalid params for profiles.create')
        with LOCK:
            STATE['bot_creates'].append(params)
            name = params.get('name') or ''
            if name == 'default' or name in BOTS:
                raise RpcError(4062, f"Profile '{name}' already exists")
            BOTS[name] = {'description': params.get('description', ''), 'ui_meta': {}}
            DELETED_PROFILES.discard(name)
            if params.get('soul'):
                SOULS[name] = {'content': params['soul'], 'rev': 1}
        return {'ok': True, 'name': name, 'path': f'/home/hermes/.hermes/profiles/{name}', 'soul_written': True,
                'model_set': False, 'mirrored': {}}
    if method == 'setup.runtime_check':
        if set(params) - {'profile'}:
            raise RpcError(4000, 'invalid params for setup.runtime_check')
        with LOCK:
            return {'ok': not BOTS.get(params.get('profile'), {}).get('_no_model', False)}
    if method in ('mcp.servers.list', 'mcp.servers.status', 'mcp.servers.test', 'mcp.servers.remove',
                  'mcp.servers.add', 'mcp.servers.oauth.start', 'mcp.servers.oauth.callback',
                  'mcp.servers.oauth.poll', 'mcp.servers.oauth.cancel', 'reload.mcp', 'plugins.manage'):
        allowed = {'mcp.servers.list': {'profile'}, 'mcp.servers.status': {'profile'}, 'reload.mcp': {'confirm'},
                   'mcp.servers.test': {'profile', 'name'}, 'mcp.servers.remove': {'profile', 'name'},
                   'mcp.servers.add': {'profile', 'name', 'config', 'bearer_token'},
                   'mcp.servers.oauth.start': {'profile', 'name', 'client_redirect_uri'},
                   'mcp.servers.oauth.callback': {'profile', 'name', 'session_id', 'code', 'state', 'error', 'iss'},
                   'mcp.servers.oauth.poll': {'profile', 'name', 'session_id'},
                   'mcp.servers.oauth.cancel': {'profile', 'name', 'session_id'},
                   'plugins.manage': {'action', 'profile', 'key', 'enable', 'name', 'accept_capabilities', 'values',
                                      'identifier', 'force', 'ref'}}[method]
        if set(params) - allowed:
            raise RpcError(4000, f'invalid params for {method}')
        with LOCK:
            if method == 'reload.mcp':
                STATE['reloads'] += 1
                if CONNECTOR_ADD.get('reload_fail'):
                    raise RpcError(5000, 'reload failed')
                return {'ok': True}
            mine = caps_of(params.get('profile'))
            if method == 'mcp.servers.list':
                return {'servers': [{k: v for k, v in s.items() if k != 'status'} for s in mine['servers']]}
            if method == 'mcp.servers.status':
                rows = []
                for s in mine['servers']:
                    row = {'name': s['name'], 'transport': s.get('transport', 'http'), 'tools': s.get('tools', 0),
                           'connected': s.get('status') == 'ok', 'disabled': not s.get('enabled', True),
                           'status': s.get('status', 'unknown'), 'source': s.get('source', 'config'),
                           'plugin': s.get('plugin')}
                    if s.get('detail') is not None:
                        row['detail'] = s.get('detail')
                    if s.get('error') is not None:
                        row['error'] = s.get('error')
                    rows.append(row)
                return {'servers': rows, 'checked_at': int(time.time())}
            if method == 'mcp.servers.test':
                STATE['mcp_tests'].append(params)
                name = params.get('name')
                row = next((s for s in mine['servers'] if s.get('name') == name), None)
                if row is None:
                    raise RpcError(4064, f"server '{name}' not found")
                if row.get('test_delay'):
                    time.sleep(float(row['test_delay']))
                if 'test_tools' in row:
                    row['status'] = 'ok'
                    tools = copy.deepcopy(row.get('test_tools') or [])
                    row['tools'] = len(tools)
                    return {'ok': True, 'tools': tools, 'error': None, 'oauth_needed': False}
                if row.get('test_fail'):
                    return {'ok': False, 'tools': [], 'error': row.get('detail', 'The server refused the connection.'),
                            'oauth_needed': bool(row.get('test_oauth'))}
                if row.get('test_oauth'):
                    row['status'] = 'needs-auth'
                    return {'ok': False, 'tools': [], 'error': 'OAuth authentication required — no token found.', 'oauth_needed': True}
                if row.get('test_ok') or row.get('status') in ('ok', 'connected'):
                    row['status'] = 'ok'
                    tools = [{'name': 'test_tool', 'description': 'A test tool.'}]
                    row['tools'] = len(tools)
                    return {'ok': True, 'tools': tools, 'error': None, 'oauth_needed': False}
                row['status'] = 'failed'
                return {'ok': False, 'tools': [], 'error': row.get('detail', 'The server refused the connection.'), 'oauth_needed': False}
            if method == 'mcp.servers.remove':
                STATE['mcp_removes'].append(params)
                name = params.get('name')
                row = next((s for s in mine['servers'] if s.get('name') == name), None)
                if row is None:
                    raise RpcError(4064, f"server '{name}' not found")
                if row.get('source') == 'plugin':
                    raise RpcError(4090, f"server '{name}' is provided by plugin '{row.get('plugin')}' and cannot be modified")
                refused = caps_refused(params.get('profile'), name)
                if refused:
                    raise RpcError(refused[0], refused[1])
                prev = next((s for s in mine['servers'] if s.get('name') == name), None)
                if prev is not None:
                    REMOVED_SERVER_ROWS[(params.get('profile'), name)] = copy.deepcopy(prev)
                mine['servers'][:] = [s for s in mine['servers'] if s.get('name') != name]
                CONNECTOR_CONFIG.get('servers', {}).pop(name, None)
                return {'ok': True, 'removed': True}
            if method == 'mcp.servers.oauth.start':
                STATE['oauth_starts'].append(params)
                if CONNECTOR_OAUTH.get('start_refuse'):
                    raise RpcError(CONNECTOR_OAUTH.get('start_code', 4001), CONNECTOR_OAUTH['start_refuse'])
                sid = f"oa_{len(OAUTH_SESSIONS) + 1}"
                redirect = params.get('client_redirect_uri') or ''
                target = 'https://gateway.example/oauth/callback' if CONNECTOR_OAUTH.get('old_redirect') else redirect
                auth_url = ('https://github.example/authorize?client_id=fixture&response_type=code&state=xyz&redirect_uri='
                            + quote(target, safe=''))
                OAUTH_SESSIONS[sid] = {'profile': params.get('profile'), 'name': params.get('name'),
                                       'redirect_uri': redirect, 'callback': None,
                                       'pending': int(CONNECTOR_OAUTH.get('pending_polls', 0)), 'auth_url': auth_url}
                return {'ok': True, 'session_id': sid, 'auth_url': auth_url, 'flow': 'loopback'}
            if method == 'mcp.servers.oauth.callback':
                STATE['oauth_callbacks'].append(params)
                sess = OAUTH_SESSIONS.get(params.get('session_id'))
                if sess is None:
                    raise RpcError(4064, 'unknown sign-in session')
                sess['callback'] = dict(params)
                return {'ok': True}
            if method == 'mcp.servers.oauth.poll':
                STATE['oauth_polls'].append(params)
                if CONNECTOR_OAUTH.get('poll_fail'):
                    raise RpcError(5000, 'poll failed')
                sess = OAUTH_SESSIONS.get(params.get('session_id'))
                if sess is None:
                    raise RpcError(4064, 'unknown sign-in session')
                if sess.get('approved'):
                    return {'ok': True, 'status': 'approved', 'session_id': params['session_id'],
                            'error_message': '', 'auth_url': sess['auth_url'], 'tools': sess.get('tools', [])}
                cb = sess.get('callback')
                if not cb:
                    return {'ok': True, 'status': 'pending', 'session_id': params['session_id'],
                            'error_message': '', 'auth_url': sess['auth_url'], 'tools': []}
                if cb.get('error') or not CONNECTOR_OAUTH.get('approve', True):
                    msg = (CONNECTOR_OAUTH.get('error_message') or cb.get('error')
                           or 'The sign-in didn’t finish. Try again.')
                    return {'ok': True, 'status': 'error', 'session_id': params['session_id'],
                            'error_message': msg, 'auth_url': sess['auth_url'], 'tools': []}
                if sess['pending'] > 0:
                    sess['pending'] -= 1
                    return {'ok': True, 'status': 'pending', 'session_id': params['session_id'],
                            'error_message': '', 'auth_url': sess['auth_url'], 'tools': []}
                mine_profile = caps_of(sess.get('profile'))
                row = next((s for s in mine_profile['servers'] if s.get('name') == sess.get('name')), None)
                tools = [{'name': f'tool{i + 1}', 'description': 'A fixture tool.'}
                         for i in range(int(CONNECTOR_OAUTH.get('tools', 4)))]
                if row is not None:
                    row['status'] = 'ok'
                    row['tools'] = len(tools)
                    row['auth'] = 'oauth'
                sess['approved'] = True
                sess['tools'] = tools
                return {'ok': True, 'status': 'approved', 'session_id': params['session_id'],
                        'error_message': '', 'auth_url': sess['auth_url'], 'tools': tools}
            if method == 'mcp.servers.oauth.cancel':
                STATE['oauth_cancels'].append(params)
                OAUTH_SESSIONS.pop(params.get('session_id'), None)
                return {'ok': True}
            if method == 'mcp.servers.add':
                STATE['mcp_adds'].append(params)
                name = params.get('name') or ''
                cfg = params.get('config') or {}
                refused = caps_refused(params.get('profile'), name)
                if refused:
                    raise RpcError(refused[0], refused[1])
                if CONNECTOR_ADD.get('add_fail_count', 0) > 0:
                    CONNECTOR_ADD['add_fail_count'] -= 1
                    raise RpcError(CONNECTOR_ADD.get('add_code', 5000), CONNECTOR_ADD.get('add_message', 'add failed'))
                if CONNECTOR_ADD.get('refuse'):
                    raise RpcError(CONNECTOR_ADD.get('code', 4090), CONNECTOR_ADD['refuse'])
                existing = next((s for s in mine['servers'] if str(s.get('name', '')).lower() == name.lower()), None)
                if existing:
                    if existing.get('source') == 'plugin':
                        raise RpcError(4090, f"server '{name}' is provided by plugin '{existing.get('plugin')}' and cannot be modified")
                    raise RpcError(4090, f"server '{name}' already exists")
                if not cfg.get('url') and not cfg.get('command'):
                    raise RpcError(4063, "config must specify a 'url' or a 'command'")
                row = {'name': name, 'enabled': True}
                prev = REMOVED_SERVER_ROWS.pop((params.get('profile'), name), None)
                if prev is not None:
                    for keep in ('test_tools', 'test_ok', 'test_oauth', 'test_fail', 'test_delay'):
                        if keep in prev:
                            row[keep] = copy.deepcopy(prev[keep])
                tool_count = len(row.get('test_tools') or []) or 3
                if cfg.get('url'):
                    row.update({'url': cfg['url'], 'transport': 'http'})
                    if cfg.get('headers'):
                        row['headers'] = list(cfg['headers'].keys())
                    if cfg.get('auth') == 'oauth' and not params.get('bearer_token'):
                        row.update({'auth': 'oauth', 'status': 'needs-auth', 'tools': 0})
                    else:
                        row.update({'status': 'ok', 'tools': tool_count})
                else:
                    row.update({'command': cfg['command'], 'args': list(cfg.get('args', [])), 'transport': 'stdio',
                                'env': list((cfg.get('env') or {}).keys()), 'status': 'ok',
                                'tools': len(row.get('test_tools') or []) or 2})
                if params.get('bearer_token'):
                    row['auth'] = 'bearer'
                mine['servers'].append(row)
                CONNECTOR_CONFIG.setdefault('servers', {})[name] = copy.deepcopy(cfg)
                return {'ok': True, 'name': name, 'server': row}
            if params.get('action') == 'list':
                return {'plugins': mine['plugins']}
            if params.get('action') == 'install':
                STATE['cap_writes'].append({'kind': 'plugin', **params})
                identifier = params.get('identifier') or ''
                if PLUGIN_INSTALL.get('delay'):
                    time.sleep(float(PLUGIN_INSTALL['delay']))
                if PLUGIN_INSTALL.get('refuse'):
                    raise RpcError(409, PLUGIN_INSTALL['refuse'])
                name = PLUGIN_INSTALL.get('name') or identifier.rstrip('/').rsplit('/', 1)[-1] or 'plugin'
                if name.endswith('.git'):
                    name = name[:-4]
                key = PLUGIN_INSTALL.get('key') or ('git:' + name)
                existing = next((p for p in mine['plugins'] if p.get('name') == name or p.get('key') == key), None)
                if existing and not params.get('force'):
                    raise RpcError(4090, f'{name} is already installed')
                row = dict(existing) if existing else {'name': name, 'key': key, 'version': '0.1.0',
                                                       'description': 'Installed from Git', 'source': 'git'}
                row.update({'name': name, 'key': key, 'source': 'git',
                            'status': 'enabled' if params.get('enable', True) else 'disabled'})
                if existing:
                    mine['plugins'][mine['plugins'].index(existing)] = row
                else:
                    mine['plugins'].append(row)
                return {'ok': True, 'plugin_name': name, 'enabled': bool(params.get('enable', True)),
                        'restart_required': bool(PLUGIN_INSTALL.get('restart_required', True)),
                        'gateway_reloaded': False,
                        'missing_env': list(PLUGIN_INSTALL.get('missing_env', [])),
                        'warnings': list(PLUGIN_INSTALL.get('warnings', [])),
                        'activation': {'name': name, 'key': key}}
            if params.get('action') == 'toggle':
                STATE['cap_writes'].append({'kind': 'plugin', **params})
                refused = caps_refused(params.get('profile'), params.get('key'))
                if refused:
                    raise RpcError(refused[0], refused[1])
                for plugin in mine['plugins']:
                    if plugin.get('key') == params.get('key'):
                        plugin['status'] = 'enabled' if params.get('enable') else 'disabled'
                return {'ok': True, 'restart_required': True, 'gateway_reloaded': False, 'missing_env': [], 'warnings': []}
            if params.get('action') == 'update':
                STATE['cap_writes'].append({'kind': 'plugin', **params})
                name = params.get('name')
                refused = caps_refused(params.get('profile'), name)
                if refused:
                    raise RpcError(refused[0], refused[1])
                for plugin in mine['plugins']:
                    if plugin.get('name') == name:
                        delta = plugin.get('consent_delta') or []
                        if delta and not params.get('accept_capabilities'):
                            return {'ok': False, 'consent_required': True, 'sha': plugin.get('catalog_sha', ''),
                                    'delta_lines': list(delta)}
                        plugin['update_available'] = False
                        if plugin.get('catalog_version'):
                            plugin['version'] = plugin['catalog_version']
                        plugin['consent_delta'] = []
                        return {'ok': True, 'sha': plugin.get('catalog_sha', ''), 'restart_required': True,
                                'gateway_reloaded': False}
                raise RpcError(4004, f'{name} not found')
            if params.get('action') == 'remove':
                STATE['cap_writes'].append({'kind': 'plugin', **params})
                name = params.get('name')
                refused = caps_refused(params.get('profile'), name)
                if refused:
                    raise RpcError(refused[0], refused[1])
                before = len(mine['plugins'])
                mine['plugins'][:] = [plugin for plugin in mine['plugins'] if plugin.get('name') != name]
                if len(mine['plugins']) == before:
                    raise RpcError(4004, f'{name} not found')
                return {'ok': True, 'name': name}
            if params.get('action') == 'settings':
                STATE['cap_writes'].append({'kind': 'plugin', **params})
                key = params.get('key')
                refused = caps_refused(params.get('profile'), key)
                if refused:
                    raise RpcError(refused[0], refused[1])
                values = params.get('values') or {}
                for plugin in mine['plugins']:
                    if plugin.get('key') == key:
                        for field in plugin.get('settings_schema') or []:
                            if field.get('key') in values:
                                field['value'] = values[field['key']]
                        return {'ok': True, 'plugin': plugin}
                raise RpcError(4004, f'{key} not found')
            raise RpcError(4063, 'unknown action')
    if method.startswith('projects.') or method == 'session.workspace.move':
        allowed = {'projects.tree': {'preview_limit', 'session_limit', 'profile'},
                   'projects.create': {'name', 'folders', 'slug', 'primary_path', 'description', 'icon', 'color',
                                       'board_slug', 'use', 'profile'},
                   'session.workspace.move': {'cwd', 'session_key', 'profile'}}.get(method)
        if allowed is None:
            raise RpcError(-32601, 'not in this fake gateway')
        if set(params) - allowed:
            raise RpcError(4000, f'invalid params for {method}')
        profile = params.get('profile') or 'default'
        with LOCK:
            if profile in PROJECTS_OFF:
                raise RpcError(-32601, f'Method not found: {method}')
            projects = PROJECTS.setdefault(profile, [])
            if method == 'projects.tree':
                STATE['project_reads'].append(profile)
                nodes = [dict({'id': p['id'], 'label': p['label'], 'path': p.get('path'), 'isAuto': bool(p.get('isAuto')),
                               'repos': []}, **{k: p[k] for k in ('folders', 'sessionIds') if k in p}) for p in projects]
                return {'projects': nodes + [{'id': 'home', 'label': 'Home', 'path': None, 'isNoProject': True, 'repos': []}],
                        'active_id': None, 'scoped_session_ids': []}
            if method == 'projects.create':
                STATE['project_creates'].append(params)
                folder = (params.get('folders') or [''])[0].replace('~', '/home/hermes', 1)
                if any(p.get('path') == folder for p in projects):
                    raise RpcError(4002, f'{folder} already belongs to project')
                made = {'id': 'p_' + uuid.uuid4().hex[:6], 'label': params['name'], 'path': folder}
                projects.append(made)
                return {'project': {'id': made['id'], 'name': made['label'], 'primary_path': folder,
                                    'folders': [{'path': folder}]}}
            STATE['moves'].append(params)
            chat = CHATS.get(params['session_key'])
            if chat is None:
                raise RpcError(4007, 'session not found')
            chat['cwd'] = params['cwd']
            return {'cwd': params['cwd'], 'branch': None, 'git_repo_root': None}
    if method == 'session.create':
        if set(params) - {'profile', 'title', 'hidden', 'follow_profile_config', 'source', 'cols', 'messages', 'cwd',
                          'cwd_explicit', 'idempotency_key', 'parent_session_id'}:
            raise ValueError('invalid params for session.create: Extra inputs are not permitted')
        seed = params.get('messages')
        if seed is not None and not isinstance(seed, list):
            raise ValueError('messages must be a list')
        with LOCK:
            CHAT_SEQ[0] += 1
            stored = f'20261219_1200{CHAT_SEQ[0]:02d}_new{CHAT_SEQ[0]:04d}'
            # Seed rows as Hermes keeps them (_coerce_seed_history): user and assistant words, "hidden" kept.
            rows = [dict({'role': m['role'], 'content': m.get('content')}, **({'display_kind': 'hidden'} if m.get('display_kind') == 'hidden' else {}))
                    for m in seed or [] if isinstance(m, dict) and m.get('role') in ('user', 'assistant') and (m.get('content') or '').strip()]
            seed_chat(stored, dict({'profile': params.get('profile') or 'default', 'title': params.get('title'),
                                    'hidden': bool(params.get('hidden')), 'started': time.time(), 'messages': rows},
                                   **({'cwd': params['cwd']} if params.get('cwd') else {})))
            # A chat made with seed rows is a thread beside the open one, which stays open; any other is opened.
            if seed is None:
                switch(stored)
            # A bot's own chat, made hidden on its first open, is that bot's canonical session from then on;
            # HQ's profiles.list reports it, the way it reports the default bot's.
            if params.get('hidden') and (params.get('profile') or 'default') != 'default':
                BOTS.setdefault(params['profile'], {})['canonical_session'] = {
                    'id': stored, 'title': params.get('title') or 'Bot Chat', 'profile': params['profile'],
                    'message_count': 0, 'started_at': int(time.time()), 'last_active': int(time.time())}
            STATE['created'].append(dict(params, stored=stored))
            info = dict(MODEL, running=False)
        return {'session_id': CHATS[stored]['runtime'], 'stored_session_id': stored, 'lazy': True, 'messages': [], 'info': info}
    if method == 'session.branch':
        if set(params) - {'session_id', 'count', 'profile', 'title'} or not isinstance(params.get('count'), int):
            raise ValueError('invalid params for session.branch')
        with LOCK:
            parent = next((stored for stored, chat in CHATS.items() if chat['runtime'] == params.get('session_id')), None)
            if parent is None:
                raise RpcError(4041, 'session not found')
            words = [row for row in CHATS[parent]['history'] if row['role'] in ('user', 'assistant')
                     and isinstance(row.get('content'), str) and row['content'].strip()][:params['count']]
            CHAT_SEQ[0] += 1
            stored = f'{parent}-branch-{CHAT_SEQ[0]}'
            title = CHATS[parent]['title']
            seed_chat(stored, {'profile': CHATS[parent]['profile'], 'title': f'{title} (branch)' if title and parent != BOT_CHAT else None,
                               'started': time.time(), 'messages': [{'role': row['role'], 'content': row['content']} for row in words]})
            STATE['branches'].append({'parent': parent, 'count': params['count'], 'stored': stored})
        return {'session_id': CHATS[stored]['runtime'], 'stored_session_id': stored, 'message_count': len(words)}
    if method == 'session.resume':
        with LOCK:
            wanted = params.get('session_id') or BOT_CHAT
            if wanted not in CHATS:
                raise RpcError(4041, f'session {wanted} not found')
            switch(wanted)
            STATE['resumes'].append(wanted)
            info = dict(MODEL, running=RUNNING.is_set() or wanted in INBOX['running'])
            fences = {'revision': CHATS[STORED].get('revision', 0), 'execution_generation': 1}
        result = {'session_id': SESSION, 'resumed': STORED, 'messages': [], 'status': 'idle', 'running': False,
                  'info': info, **fences}
        waiting = open_requests()
        if waiting:
            result['open_requests'] = waiting
        return result
    if method == 'session.events.since':
        if set(params) - {'session_id', 'last_seen', 'profile'} or not params.get('session_id'):
            raise ValueError('invalid params for session.events.since')
        with LOCK:
            STATE['probes'] += 1
        return {'events': [], 'latest_seq': 0, 'truncated': False, 'count': 0, 'open_requests': open_requests()}
    if method == 'clarify.lock':
        if set(params) - {'request_id', 'question_id', 'answer', 'profile'}:
            raise ValueError('invalid params for clarify.lock: Extra inputs are not permitted')
        with LOCK:
            entry = ASKS.get(params.get('request_id'))
            if entry is None:
                return {'status': 'expired'}
            qids = [q['qid'] for q in entry.params['questions']]
            if params.get('question_id') not in qids:
                raise ValueError(f"unknown question_id '{params.get('question_id')}'")
            entry.locks[params['question_id']] = params.get('answer')
            STATE['locks'].append({'question_id': params['question_id'], 'answer': params.get('answer')})
            remaining = [q for q in qids if q not in entry.locks]
        if not remaining:
            settle_ask(entry, {'answers': dict(entry.locks)}, 'clarify.lock')
        return {'status': 'ok', 'remaining': remaining}
    if method == 'prompt.submit':
        if not isinstance(params.get('text'), str) or not params.get('session_id'):
            raise ValueError('prompt.submit needs session_id and text')
        # A canonical owner refuses an admission that doesn't name itself, before anything else.
        if not isinstance(params.get('submission_id'), str) or not params.get('submission_id'):
            raise RpcError(4001, 'invalid_params')
        with LOCK:
            other = next((stored for stored, chat in CHATS.items() if chat['runtime'] == params['session_id']), None)
        if other is not None and other != STORED:
            with LOCK:
                STATE['thread_prompts'].append({'stored': other, 'text': params['text']})
            store('user', params['text'], chat=other)
            with LOCK:
                row_id = CHATS[other]['history'][-1]['id']
            threading.Thread(target=thread_turn, args=(other, params['text']), daemon=True).start()
            return {'status': 'streaming', 'user_row_id': row_id}
        survivors = None
        if 'truncate_before_row_id' in params:
            before = params['truncate_before_row_id']
            if params.get('confirm_truncate') is not True:
                raise RpcError(4022, 'truncate needs confirm_truncate')
            with LOCK:
                if not any(row['id'] == before for row in HISTORY):
                    raise RpcError(4041, f'row {before} is not in this session')
                HISTORY[:] = [row for row in HISTORY if row['id'] < before]
                kept = {row['id'] for row in HISTORY}
                STATE['truncates'].append({'before': before, 'text': params['text']})
            survivors = {str(row): (row if row in kept else None) for row in params.get('rebind_survivor_row_ids') or []}
        if params['text'].startswith('cancel me'):
            # Hermes 0.23's receipt for an admission withdrawn before it ran: no row, no turn.
            with LOCK:
                STATE['prompts'].append({'session_id': params['session_id'], 'text': params['text'], 'cancelled': True})
            return {'status': 'cancelled'}
        with LOCK:
            STATE['prompts'].append({'session_id': params['session_id'], 'text': params['text'], 'profile': params.get('profile'),
                                     'submission_id': params.get('submission_id'),
                                     'queued': bool(params.get('queued')), 'mid_turn': RUNNING.is_set(),
                                     'api_text': params.get('api_text'), 'surface': params.get('surface'),
                                     'voice_context': params.get('voice_context')})
        with LOCK:
            images = PENDING_IMAGES[:]
            PENDING_IMAGES.clear()
        # The stored row names the photos that went with it, as Hermes keeps them (spec §7.1).
        store('user', ''.join(f'@image:`{image}`\n' for image in images) + params['text'])
        with LOCK:
            row_id = HISTORY[-1]['id']
        threading.Thread(target=turn, args=(params['text'],), daemon=True).start()
        answer = {'status': 'streaming', 'user_row_id': row_id}
        if survivors is not None:
            answer['survivor_row_id_map'] = survivors
        return answer
    if method.startswith('session.foreign.'):
        allowed = {'session.foreign.list': {'profile', 'source', 'offset', 'limit'},
                   'session.foreign.preview': {'profile', 'id'}, 'session.foreign.import': {'profile', 'id'}}[method]
        if set(params) - allowed:
            raise RpcError(4000, f'invalid params for {method}')
        with LOCK:
            STATE['foreign'].append(dict(params, method=method))
            if FOREIGN['error']:
                raise RpcError(5000, 'could not read the logs')
            rows = foreign_rows()
            if method == 'session.foreign.list':
                if params.get('source'):
                    rows = [r for r in rows if r['source'] == params['source']]
                offset, limit = int(params.get('offset', 0)), int(params.get('limit', 50))
                page = rows[offset:offset + limit]
                return {'sessions': page, 'next_offset': offset + limit if offset + limit < len(rows) else None,
                        'host': 'fixture-box', 'unreadable': 3}
            row = next((r for r in rows if r['id'] == params.get('id')), None)
            if row is None:
                raise RpcError(4040, 'unknown session')
            already = FOREIGN['imported'].get(row['id'])
            if method == 'session.foreign.preview':
                # A conversation the fixture says is already in Hermes is a chat there too, so Open in Hermes opens it.
                if already and already not in CHATS:
                    seed_chat(already, {'title': row['title'] or row['label'], 'last_active': time.time(),
                                        'messages': [{'role': 'user', 'content': 'The login page forgets my password.'},
                                                     {'role': 'assistant', 'content': 'I changed the form so it keeps the value.'}]})
                return {'messages': [{'role': 'user', 'content': 'The login page forgets my password.'},
                                     {'role': 'assistant', 'content': 'I changed the form so it keeps the value.'}],
                        'total': 40, 'truncated': True, 'already_imported': already, 'cwd': row['cwd']}
            if already:
                return {'session_id': already, 'already_imported': True}
            stored = 'imported-' + row['id'][-4:]
            seed_chat(stored, {'title': row['title'] or row['label'], 'last_active': time.time(),
                               'messages': [{'role': 'user', 'content': 'The login page forgets my password.'}]})
            FOREIGN['imported'][row['id']] = stored
            return {'session_id': stored, 'already_imported': False}
    if method == 'process.list':
        if set(params) - {'session_id', 'profile'} or not params.get('session_id'):
            raise RpcError(4000, 'invalid params for process.list')
        with LOCK:
            STATE['process_reads'] += 1
            STATE['process_params'].append(dict(params))
            return {'processes': list(PROCESSES)}
    if method == 'inbox.list':
        if set(params) - {'limit', 'profile'}:
            raise RpcError(4000, 'invalid params for inbox.list')
        with LOCK:
            STATE['inbox_calls'].append({'method': method, 'params': dict(params)})
            delay, unsupported, fail = INBOX['list_delay'], INBOX['unsupported'], INBOX['list_fail']
        if delay:
            time.sleep(delay)
        if unsupported:
            raise RpcError(-32601, 'Method not found: inbox.list')
        if fail:
            raise RpcError(5000, 'inbox list failed')
        profile = params.get('profile')
        with LOCK:
            rows = [dict(i) for i in INBOX['items']
                    if not profile or profile == 'all' or (i.get('profile') or 'default') == profile]
            for i in rows:
                if i.get('session_id') in INBOX['running']:
                    i['running'] = True
            rows = rows[:int(params.get('limit') or 200)]
            unread = INBOX['unread_count'] if INBOX['unread_count'] is not None else sum(1 for i in rows if i.get('unread'))
            return {'items': rows, 'unread_count': unread}
    if method == 'inbox.read':
        if set(params) - {'session_id', 'read', 'profile'} or not params.get('session_id'):
            raise RpcError(4000, 'invalid params for inbox.read')
        sid = params['session_id']
        read = params.get('read', True)
        with LOCK:
            STATE['inbox_calls'].append({'method': method, 'params': dict(params)})
            delay = INBOX['read_delay']
            fail = INBOX['read_fail'] or sid in INBOX['read_fail_ids']
        if delay:
            time.sleep(delay)
        if fail:
            raise RpcError(-32000, 'disk busy')
        with LOCK:
            item = next((i for i in INBOX['items'] if i.get('session_id') == sid), None)
            if item is None:
                raise RpcError(4040, f'unknown inbox item {sid}')
            item['unread'] = not bool(read)
            return {'session_id': sid, 'unread': not bool(read)}
    if method == 'session.usage':
        if set(params) - {'session_id', 'profile'} or not params.get('session_id'):
            raise RpcError(4000, 'invalid params for session.usage')
        return session_usage_answer()
    if method == 'session.context_breakdown':
        if set(params) - {'session_id', 'profile'} or not params.get('session_id'):
            raise RpcError(4000, 'invalid params for session.context_breakdown')
        return {'context_max': 128000, 'context_used': 32000, 'context_percent': 25, 'context_estimated': True}
    if method == 'billing.state':
        if set(params) - {'profile'} or 'profile' not in params:
            raise RpcError(4000, 'invalid params for billing.state')
        if USAGE['billingFail']:
            return {'logged_in': True, 'free_tier_account': False, 'error': 'portal timeout'}
        return {'logged_in': True, 'free_tier_account': False,
                'usage': {'available': True, 'total_spendable_display': '$7.50'}, 'balance_display': '$3.40'}
    if method == 'session.worktrees':
        if set(params) - {'session_id', 'profile'} or not params.get('session_id'):
            raise RpcError(4000, 'invalid params for session.worktrees')
        sid = params['session_id']
        with LOCK:
            STATE['worktree_reads'].append(dict(params))
            if WORKTREES['unsupported']:
                raise RpcError(-32601, 'Method not found: session.worktrees')
            rows = WORKTREES['sessions'].get(sid)
            if rows is None:
                for stored, chat in CHATS.items():
                    if chat.get('runtime') == sid and stored in WORKTREES['sessions']:
                        rows = WORKTREES['sessions'][stored]
                        break
                    if stored == sid and stored in WORKTREES['sessions']:
                        rows = WORKTREES['sessions'][stored]
                        break
            return {'worktrees': list(rows or [])}
    if method == 'session.compress':
        if set(params) - {'session_id', 'profile', 'focus_topic'} or not params.get('session_id'):
            raise RpcError(4000, 'invalid params for session.compress')
        with LOCK:
            STATE['compresses'].append(dict(params))
        mode = COMPRESS['mode']
        if mode == 'old':
            raise RpcError(-32601, 'Method not found: session.compress')
        if mode == 'error':
            raise RpcError(5000, 'compress failed')
        if mode == 'pending':
            return {'status': 'pending', 'message': 'still compressing'}
        if mode == 'noop':
            return {'status': 'compressed', 'removed': 0, 'summary': {'headline': 'Nothing to compress.', 'noop': True}}
        if mode == 'aborted':
            return {'status': 'aborted', 'summary': {'headline': 'Compression was stopped.', 'aborted': True}}
        return {'status': 'compressed', 'removed': 12,
                'summary': {'headline': 'Compressed 12 messages', 'token_line': '48.2k → 9.1k tokens', 'note': '',
                            'aborted': False, 'noop': False}}
    if method in ('prompt.btw', 'prompt.background'):
        if set(params) - {'session_id', 'text', 'profile'} or not params.get('session_id') or not isinstance(params.get('text'), str) or not params.get('text'):
            raise RpcError(4000, f'invalid params for {method}')
        with LOCK:
            STATE['side_tasks'].append({'method': method, 'params': dict(params)})
            task_id = f'side-{len(STATE["side_tasks"])}'
        return {'task_id': task_id}
    if method == 'slash.exec':
        if set(params) - {'session_id', 'command', 'profile', 'ask_owner', 'attachments'} or not params.get('command'):
            raise RpcError(4000, 'invalid params for slash.exec')
        with LOCK:
            STATE['slash_execs'].append(dict(params))
        name, _, arg = params['command'].partition(' ')
        if name == 'status':
            return {'output': 'Session: fixture\nModel: fixture-model'}
        if name == 'usage':
            if USAGE['usageFail']:
                raise RpcError(5030, 'usage worker failed')
            return {'output': usage_output()}
        if name == 'compress':
            return {'output': f'Compressed 12 messages into 3' + (f' (focus: {arg})' if arg else ''), 'warning': ''}
        if name == 'release-notes':
            return {'type': 'skill', 'message': '[Skill: release-notes] Draft release notes. ' + arg, 'display': '/release-notes ' + arg}
        if name == 'idea':
            return {'type': 'prefill', 'message': 'Write an idea about ', 'notice': ''}
        raise RpcError(4044, f'unknown command: /{name}')
    if method == 'command.dispatch':
        if set(params) - {'name', 'arg', 'session_id', 'profile'}:
            raise RpcError(4000, 'invalid params for command.dispatch')
        with LOCK:
            STATE['dispatches'].append(dict(params))
        if params.get('name') == 'rn':
            return {'type': 'alias', 'target': 'release-notes'}
        raise RpcError(4044, 'not a command')
    if method == 'commands.catalog':
        if set(params) - {'session_id', 'profile'}:
            raise RpcError(4000, 'invalid params for commands.catalog: Extra inputs are not permitted')
        with LOCK:
            STATE['catalog_params'].append(dict(params))
        return slash_catalog()
    if method == 'complete.slash':
        if set(params) - {'text', 'session_id', 'profile'}:
            raise RpcError(4000, 'invalid params for complete.slash: Extra inputs are not permitted')
        text = params.get('text') or ''
        with LOCK:
            STATE['completions'].append(text)
        if ' ' in text:
            name, _, rest = text.partition(' ')
            options = SLASH_OPTIONS.get(name, [])
            word = rest.split(' ')[-1]
            return {'items': [{'text': o, 'display': o, 'meta': ''} for o in options if o.startswith(word)],
                    'replace_from': len(text) - len(word)}
        query = text[1:].lower()
        items = [{'text': c, 'display': c, 'meta': d, 'kind': 'skill' if c in SLASH_SKILLS else 'command'}
                 for c, d in [p for _, rows in SLASH_CATEGORIES for p in rows] + list(SLASH_SKILLS.items())
                 if c[1:].startswith(query)]
        return {'items': items}
    if method.startswith('vault.'):
        with LOCK:
            return vault_rpc(method, params)
    if method == 'delegation.status':
        if set(params) - {'profile'}:
            raise RpcError(4000, 'invalid params for delegation.status: Extra inputs are not permitted')
        with LOCK:
            STATE['delegation_params'].append(dict(params))
            mine = DELEGATION.get(params.get('profile', 'default'), {})
        return {'active': list(mine.get('active', [])), 'paused': bool(mine.get('paused')),
                'max_spawn_depth': 3, 'max_concurrent_children': 8}
    if method in ('session.redirect', 'session.steer'):
        if set(params) - {'session_id', 'text', 'profile'}:
            raise ValueError(f'invalid params for {method}: Extra inputs are not permitted')
        if not params.get('text'):
            raise RpcError(4002, 'text is required')
        with LOCK:
            how = REDIRECT['redirect' if method == 'session.redirect' else 'steer']
            STATE['redirects' if method == 'session.redirect' else 'steers'].append({'text': params['text'], 'answer': how})
        if how == '4010':
            raise RpcError(4010, 'agent does not support active-turn redirect')
        if not RUNNING.is_set() or how == 'rejected':
            return {'status': 'rejected', 'text': params['text'], 'delivered': False}
        if how == 'live':
            return {'status': 'rejected', 'text': params['text']}
        store('user', params['text'])
        if how == 'queued' and method == 'session.redirect':
            threading.Thread(target=turn, args=(params['text'],), daemon=True).start()
            return {'status': 'queued', 'text': params['text']}
        with LOCK:
            TURN['redirect'] = params['text']
        return {'status': 'redirected' if method == 'session.redirect' else 'queued', 'text': params['text']}
    if method == 'model.options':
        if set(params) - {'profile', 'session_id', 'explicit_only', 'include_unconfigured', 'refresh'}:
            raise ValueError('invalid params for model.options: Extra inputs are not permitted')
        with LOCK:
            STATE['model_options'].append(params)
            return {'providers': catalog_answer(), 'model': MODEL['model'], 'provider': MODEL['provider']}
    if method == 'config.set':
        if set(params) - {'profile', 'key', 'value', 'session_id', 'scope', 'confirm_expensive_model'}:
            raise ValueError('invalid params for config.set: Extra inputs are not permitted')
        key, value = params.get('key'), params.get('value') or ''
        with LOCK:
            STATE['config_sets'].append(params)
        if key == 'model':
            parts = value.split()
            if not parts:
                raise RpcError(4002, 'model value required')
            model, provider = parts[0], parts[parts.index('--provider') + 1] if '--provider' in parts else MODEL['provider']
            known = any(model in p['models'] for p in CATALOG if p['slug'] == provider)
            if not known:
                raise RpcError(5001, f"Model switch to {model} failed (not in {provider}); staying on {MODEL['model']}.")
            answer = {'key': 'model', 'value': model, 'warning': '', 'confirm_required': False, 'confirm_message': '', 'scope': 'session'}
            if 'opus' in model and not params.get('confirm_expensive_model'):
                answer.update(confirm_required=True, warning='Opus costs more.', confirm_message='Opus costs more per message. Switch anyway?')
                return answer
            with LOCK:
                MODEL.update(model=model, provider=provider)
                info = dict(MODEL)
            if RUNNING.is_set():
                answer['deferred'] = True
            emit('session.info', info)
            return answer
        if key == 'reasoning':
            if value not in ('none', 'minimal', 'low', 'medium', 'high', 'xhigh', 'max', 'ultra'):
                raise RpcError(4002, f'unknown reasoning value: {value}')
            with LOCK:
                MODEL['reasoning_effort'] = value
                info = dict(MODEL)
            emit('session.info', info)
            return {'key': 'reasoning', 'value': value}
        if key == 'fast':
            with LOCK:
                caps = next((p['capabilities'].get(MODEL['model'], {}) for p in CATALOG if p['slug'] == MODEL['provider']), {})
            if not caps.get('fast'):
                raise RpcError(4002, 'fast mode is not available for this model')
            with LOCK:
                MODEL['fast'] = value == 'fast'
                info = dict(MODEL)
            emit('session.info', info)
            return {'key': 'fast', 'value': value}
        raise RpcError(4002, f'unknown key: {key}')
    if method == 'session.mutate':
        if set(params) - {'session_id', 'request_id', 'expected_revision', 'expected_generation', 'operation', 'payload'}:
            raise ValueError('invalid params for session.mutate: Extra inputs are not permitted')
        if (not isinstance(params.get('payload'), dict) or not isinstance(params.get('operation'), str)
                or not params.get('session_id') or not params.get('request_id')
                or not isinstance(params.get('expected_revision'), int)):
            raise ValueError('invalid params for session.mutate')
        with LOCK:
            STATE['mutates'].append(params)
            chat = next((kept for kept in CHATS.values() if kept['runtime'] == params['session_id']), None)
        if chat is None:
            raise RpcError(4041, f"session {params['session_id']} not found")
        operation, payload = params['operation'], params['payload']
        if operation != 'model':
            raise ValueError(f"unknown mutation: {operation}")
        if (set(payload) - {'model', 'provider', 'confirm', 'reasoning'} or not isinstance(payload.get('model'), str)
                or not payload['model'].strip() or any(not isinstance(v, str) or not v.strip() for v in payload.values())):
            raise ValueError('invalid params for session.mutate model payload')
        if params.get('expected_generation') is None:
            raise ValueError('a model pick needs expected_generation')
        model = payload['model']
        provider = payload.get('provider') or MODEL['provider']
        if not any(model in entry['models'] for entry in CATALOG if entry['slug'] == provider):
            return {'session_id': params['session_id'], 'operation': operation, 'status': 'refused',
                    'reason': 'model_resolution_failed'}
        with LOCK:
            revision = chat.get('revision', 0)
            if params['expected_revision'] != revision:
                raise RpcError(4001, 'revision_conflict', {'reason': 'revision_conflict'})
            if params['expected_generation'] != FENCE['generation']:
                raise RpcError(4001, 'stale_generation', {'reason': 'stale_generation'})
            if 'opus' in model and payload.get('confirm') != 'opus-token':
                # Nothing is written: the token said in payload.confirm is the only yes taken.
                return {'session_id': params['session_id'], 'operation': operation, 'status': 'confirmation_required',
                        'confirm_required': True, 'confirm': 'opus-token', 'target_model': model,
                        'target_provider': provider,
                        'confirm_message': 'Opus costs more per message. Switch anyway?'}
            chat['revision'] = revision + 1
            MODEL.update(model=model, provider=provider)
            info = dict(MODEL)
        emit('session.info', info)
        return {'session_id': params['session_id'], 'operation': operation,
                'status': 'deferred' if RUNNING.is_set() else 'applied',
                'model': model, 'provider': provider, 'revision': revision + 1,
                'execution_generation': FENCE['generation']}
    if method in ('image.attach', 'file.attach', 'image.detach'):
        with LOCK:
            path = params.get('path') or ''
            if method == 'image.detach':
                if path in PENDING_IMAGES:
                    PENDING_IMAGES.remove(path)
                STATE['detached'].append(path)
                return {'detached': True}
            data_url = params.get('data_url')
            if method == 'file.attach' and isinstance(data_url, str) and data_url.startswith('data:'):
                try:
                    raw = base64.b64decode(data_url.split(',', 1)[1])
                except Exception:
                    raise RpcError(5000, 'bad data_url')
                name = params.get('name') or 'attachment.bin'
                kept = '/tmp/fixture/' + name
                FILES[kept] = raw
                digest = hashlib.sha256(raw).hexdigest()
                if 'screen' in name:
                    SCREEN['attach'].append({'name': name, 'bytes': len(raw), 'sha256': digest})
                return {'attached': True, 'name': name, 'path': kept, 'ref_path': kept,
                        'ref_text': '@file:`%s`' % kept, 'uploaded': True}
            STATE['attached'].append({'method': method, 'path': path, 'name': params.get('name')})
            if path not in FILES:
                raise RpcError(4041, f'{path} is not on this gateway')
            if method == 'image.attach':
                if UPLOAD['refuse_image']:
                    return {'attached': False, 'message': UPLOAD['refuse_image']}
                PENDING_IMAGES.append(path)
                return {'attached': True, 'path': path, 'count': len(PENDING_IMAGES)}
            if UPLOAD['copy']:
                kept = UPLOAD['root'] + '/uploads/' + (params.get('name') or path.rsplit('/', 1)[-1])
                FILES[kept] = FILES[path]
                return {'attached': True, 'uploaded': True, 'path': kept, 'ref_text': f'@file:`{kept}`'}
            return {'attached': True, 'path': path, 'ref_text': f'@file:`{path}`'}
    if method == 'message.react':
        if set(params) - {'session_id', 'profile', 'emoji', 'author', 'row_id', 'newest_role'}:
            raise ValueError('invalid params for message.react: Extra inputs are not permitted')
        with LOCK:
            if 'row_id' in params:
                target = next((row for row in HISTORY if row['id'] == params['row_id']), None)
            else:
                target = next((row for row in reversed(HISTORY) if row['role'] == params.get('newest_role')), None)
            if target is None:
                raise RpcError(4041, 'no such message')
            author = params.get('author') or 'user'
            kept = [r for r in target.get('reactions', []) if r['author'] != author]
            if params.get('emoji'):
                kept.append({'emoji': params['emoji'], 'author': author, 'at': time.time()})
            target['reactions'] = kept
            STATE['reactions'].append({'row_id': target['id'], 'emoji': params.get('emoji'), 'by': 'row_id' if 'row_id' in params else 'newest_role'})
            return {'row_id': target['id'], 'reactions': kept}
    if method == 'session.interrupt':
        with LOCK:
            STATE['interrupts'].append({'session_id': params.get('session_id'), 'profile': params.get('profile')})
        TURN['cancel'].set()
        return {'status': 'interrupted'}
    if method == 'approval.pending':
        with LOCK:
            STATE['pending_params'].append(params)
        if set(params) - {'session_id', 'profile'} or not params.get('session_id'):
            raise ValueError('invalid params for approval.pending')
        with LOCK:
            return {'approvals': [e.params() for e in QUEUE.values()]}
    if method == 'approval.respond':
        with LOCK:
            named = params.get('request_id')
            target = [e for e in QUEUE.values() if e.request_id == named] if named else list(QUEUE.values())[:1]
        return {'resolved': sum(settle(e, params.get('choice') or 'deny', 'approval.respond') for e in target)}
    raise LookupError(method)


def presence_frame():
    with LOCK:
        browsers = copy.deepcopy(PRESENCE['browsers'])
    return {'schema': 'dispatch-browser.list.v3', 'protocol': 3, 'browsers': browsers}


def broadcast_presence():
    frame = presence_frame()
    with LOCK:
        live = list(PLUGIN_SOCKETS)
    for sock in live:
        try:
            sock.send(frame)
        except OSError:
            pass


def watch_state_message():
    with LOCK:
        tabs = copy.deepcopy(WATCH_STATE['tabs'])
        state = {'type': 'state', 'tabs': tabs, 'tab': WATCH_STATE['tab'], 'follow': WATCH_STATE['follow'],
                 'control': copy.deepcopy(WATCH_STATE['control']), 'ask': WATCH_STATE['ask']}
    return state


def broadcast_watch_state():
    message = watch_state_message()
    with LOCK:
        live = list(WATCH_SOCKETS)
    for sock in live:
        try:
            sock.send(message)
        except OSError:
            pass


def watch_frame_message(seq, tab, epoch):
    return {'type': 'frame', 'seq': seq, 'tab': tab, 'epoch': epoch, 'width': 2, 'height': 2,
            'image': 'data:image/jpeg;base64,' + WATCH_JPEG_B64}


def watch_websocket(connection, key, row_id):
    accept = auth.base64.b64encode(auth.hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
    connection.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                        f'Sec-WebSocket-Accept: {accept}\r\n\r\n').encode())
    sock = Socket(connection)
    with LOCK:
        WATCH_SOCKETS.append(sock)
    try:
        sock.send(watch_state_message())
    except OSError:
        pass

    def read(count):
        data = b''
        while len(data) < count:
            chunk = connection.recv(count - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    try:
        while True:
            first, second = read(2)
            opcode, length = first & 0x0F, second & 0x7F
            if length == 126:
                length = struct.unpack('>H', read(2))[0]
            elif length == 127:
                length = struct.unpack('>Q', read(8))[0]
            mask = read(4) if second & 0x80 else b'\0\0\0\0'
            data = bytes(b ^ mask[i % 4] for i, b in enumerate(read(length)))
            if opcode == 8:
                connection.sendall(b'\x88\x00')
                return
            if opcode == 9:
                connection.sendall(bytes([0x8A, len(data)]) + data)
                continue
            if opcode not in (1, 2):
                continue
            try:
                message = json.loads(data)
            except ValueError:
                continue
            if not isinstance(message, dict):
                continue
            with LOCK:
                STATE['watch_calls'].append({'row': row_id, **copy.deepcopy(message)})
                kind = message.get('type')
                if kind == 'ack':
                    STATE['watch_acks'].append(message.get('seq'))
                elif kind == 'view':
                    WATCH_STATE['view'] = {'width': message.get('width'), 'height': message.get('height'),
                                           'scale': message.get('scale')}
                elif kind == 'take':
                    WATCH_STATE['control'] = {'state': 'person', 'mine': True,
                                              'epoch': int(WATCH_STATE['control'].get('epoch') or 0) + 1}
                elif kind == 'give':
                    WATCH_STATE['control'] = {'state': 'bot', 'mine': False,
                                              'epoch': int(WATCH_STATE['control'].get('epoch') or 0) + 1}
                elif kind == 'follow':
                    WATCH_STATE['follow'] = True
                elif kind == 'tab' and any(t.get('id') == message.get('id') for t in WATCH_STATE['tabs']):
                    WATCH_STATE['tab'] = message.get('id')
                reply_state = kind in ('take', 'give', 'follow', 'tab')
            if reply_state:
                broadcast_watch_state()
    except (ConnectionError, OSError):
        return
    finally:
        with LOCK:
            if sock in WATCH_SOCKETS:
                WATCH_SOCKETS.remove(sock)


class TerminalSocket:
    def __init__(self, connection, session=''):
        self.connection = connection
        self.session = session
        self.lock = threading.Lock()
        self._closed = False

    def _frame(self, opcode, payload):
        n = len(payload)
        if n < 126:
            head = bytes([0x80 | opcode, n])
        elif n < 65536:
            head = bytes([0x80 | opcode, 126]) + struct.pack('>H', n)
        else:
            head = bytes([0x80 | opcode, 127]) + struct.pack('>Q', n)
        with self.lock:
            if self._closed:
                return
            self.connection.sendall(head + payload)

    def send_json(self, payload):
        self._frame(1, json.dumps(payload).encode())

    def send_binary(self, data):
        self._frame(2, bytes(data))

    def close_terminal(self, code=1000, reason=''):
        payload = struct.pack('>H', code) + reason.encode()[:120]
        with self.lock:
            if self._closed:
                return
            self._closed = True
            try:
                if len(payload) < 126:
                    head = bytes([0x88, len(payload)])
                else:
                    head = bytes([0x88, 126]) + struct.pack('>H', len(payload))
                self.connection.sendall(head + payload)
            except OSError:
                pass


def terminal_answer():
    sessions = []
    with LOCK:
        for sid, sess in TERMINAL['sessions'].items():
            sessions.append({'id': sid, 'printed': sess['printed'].decode('utf-8', 'replace'),
                             'printed_len': len(sess['printed']), 'finished': sess.get('finished', False),
                             'cols': sess.get('cols', 80), 'rows': sess.get('rows', 24),
                             'sockets': sum(1 for sock in TERMINAL['sockets'] if sock.session == sid)})
        return {'addon': TERMINAL['addon'], 'supported': TERMINAL['supported'], 'off': TERMINAL['off'],
                'blocked': TERMINAL['blocked'], 'full': TERMINAL['full'], 'echo': TERMINAL['echo'],
                'dials': TERMINAL['dials'], 'sockets': len(TERMINAL['sockets']),
                'calls': copy.deepcopy(TERMINAL['calls']), 'sessions': sessions}


def terminal_fixture(body):
    actions = []
    with LOCK:
        if body.pop('reset', False):
            TERMINAL.update({'addon': 'ready', 'supported': True, 'off': False, 'blocked': False, 'full': False,
                             'echo': True, 'dials': 0, 'calls': [], 'sessions': {}})
        if 'addon' in body:
            TERMINAL['addon'] = body['addon']
        for key_ in ('supported', 'off', 'blocked', 'full', 'echo'):
            if key_ in body:
                TERMINAL[key_] = bool(body[key_])
        target = body.get('session') or next(iter(TERMINAL['sessions']), '')
        if 'output' in body:
            text = str(body['output']).encode()
            sess = TERMINAL['sessions'].setdefault(target, {'printed': b'', 'finished': False, 'cols': 80, 'rows': 24})
            sess['printed'] += text
            for sock in [sock for sock in TERMINAL['sockets'] if sock.session == target]:
                actions.append(('binary', sock, text))
        if 'exit' in body:
            code = body['exit'] if isinstance(body['exit'], int) and not isinstance(body['exit'], bool) else 0
            sess = TERMINAL['sessions'].setdefault(target, {'printed': b'', 'finished': False, 'cols': 80, 'rows': 24})
            sess['finished'] = True
            for sock in [sock for sock in TERMINAL['sockets'] if sock.session == target]:
                actions.append(('json', sock, {'type': 'exit', 'code': code}))
                actions.append(('close', sock, 1000, ''))
        if 'close' in body:
            code = int(body.get('close') or 0)
            reason = str(body.get('reason') or '')
            for sock in [sock for sock in TERMINAL['sockets'] if sock.session == target]:
                actions.append(('close', sock, code, reason))
        if body.get('ping'):
            for sock in [sock for sock in TERMINAL['sockets'] if sock.session == target]:
                actions.append(('json', sock, {'type': 'ping'}))
    for action in actions:
        try:
            if action[0] == 'binary':
                action[1].send_binary(action[2])
            elif action[0] == 'json':
                action[1].send_json(action[2])
            elif action[0] == 'close':
                action[1].close_terminal(action[2], action[3])
        except OSError:
            pass
    return terminal_answer()


def terminal_websocket(connection, key, query):
    accept = auth.base64.b64encode(auth.hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
    connection.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                        f'Sec-WebSocket-Accept: {accept}\r\n\r\n').encode())
    session_id = query.get('session', '')
    t = TerminalSocket(connection, session_id)
    if not re.fullmatch(r'[0-9a-f]{32}', session_id):
        t.close_terminal(4400, 'bad session')
        return
    if not TERMINAL['supported']:
        t.close_terminal(4501, "This computer can't open a terminal")
        return
    if TERMINAL['off']:
        t.close_terminal(4403, 'Terminal is turned off on this computer')
        return
    if TERMINAL['full']:
        t.close_terminal(4429, 'Too many shells')
        return
    try:
        cols = int(query.get('cols') or 80)
        rows = int(query.get('rows') or 24)
        since = int(query.get('since') or 0)
    except ValueError:
        cols, rows, since = 80, 24, 0
    with LOCK:
        sess = TERMINAL['sessions'].setdefault(session_id, {'printed': b'', 'finished': False, 'cols': cols, 'rows': rows})
        sess['cols'] = cols
        sess['rows'] = rows
        sess['finished'] = False
        total = len(sess['printed'])
        start = since if 0 <= since <= total else 0
        data = sess['printed'][start:]
        resumed = total > 0
        TERMINAL['sockets'].append(t)
        TERMINAL['dials'] += 1
        TERMINAL['calls'].append({'type': 'connect', 'session': session_id, 'cols': cols, 'rows': rows,
                                  'since': since, 'start': start})
    try:
        t.send_json({'type': 'ready', 'session': session_id, 'offset': start, 'shell': 'zsh', 'resumed': resumed})
        if data:
            t.send_binary(data)
    except OSError:
        pass

    def read(count):
        data = b''
        while len(data) < count:
            chunk = connection.recv(count - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    try:
        while True:
            first, second = read(2)
            opcode, length = first & 0x0F, second & 0x7F
            if length == 126:
                length = struct.unpack('>H', read(2))[0]
            elif length == 127:
                length = struct.unpack('>Q', read(8))[0]
            mask = read(4) if second & 0x80 else b'\0\0\0\0'
            payload = bytes(b ^ mask[i % 4] for i, b in enumerate(read(length)))
            if opcode == 8:
                return
            if opcode == 9:
                t._frame(10, payload)
                continue
            if opcode == 10:
                continue
            if opcode == 2:
                text = payload.decode('utf-8', 'replace')
                with LOCK:
                    TERMINAL['calls'].append({'type': 'input', 'session': session_id, 'text': text,
                                              'data': base64.b64encode(payload).decode()})
                    echo = TERMINAL['echo']
                    if echo:
                        sess = TERMINAL['sessions'].setdefault(session_id, {'printed': b'', 'finished': False, 'cols': cols, 'rows': rows})
                        sess['printed'] += payload
                        live = [sock for sock in TERMINAL['sockets'] if sock.session == session_id]
                if echo:
                    for sock in live:
                        try:
                            sock.send_binary(payload)
                        except OSError:
                            pass
                continue
            if opcode != 1:
                continue
            try:
                message = json.loads(payload)
            except ValueError:
                continue
            if not isinstance(message, dict):
                continue
            kind = message.get('type')
            if kind == 'end':
                with LOCK:
                    TERMINAL['calls'].append({'type': 'end', 'session': session_id})
                    sess = TERMINAL['sessions'].setdefault(session_id, {'printed': b'', 'finished': False, 'cols': cols, 'rows': rows})
                    sess['finished'] = True
                    live = [sock for sock in TERMINAL['sockets'] if sock.session == session_id]
                for sock in live:
                    try:
                        sock.send_json({'type': 'exit', 'code': 0})
                        sock.close_terminal(1000, '')
                    except OSError:
                        pass
                return
            if kind == 'ping':
                with LOCK:
                    TERMINAL['calls'].append({'type': 'ping', 'session': session_id})
                try:
                    t.send_json({'type': 'pong'})
                except OSError:
                    pass
                continue
            if kind == 'resize':
                with LOCK:
                    TERMINAL['calls'].append({'type': 'resize', 'session': session_id,
                                              'cols': message.get('cols'), 'rows': message.get('rows')})
                    sess = TERMINAL['sessions'].setdefault(session_id, {'printed': b'', 'finished': False, 'cols': cols, 'rows': rows})
                    sess['cols'] = message.get('cols') or cols
                    sess['rows'] = message.get('rows') or rows
                continue
            with LOCK:
                TERMINAL['calls'].append({'type': str(kind), 'session': session_id, **copy.deepcopy(message)})
    except (ConnectionError, OSError):
        return
    finally:
        with LOCK:
            if t in TERMINAL['sockets']:
                TERMINAL['sockets'].remove(t)


def plugin_websocket(connection, key):
    accept = auth.base64.b64encode(auth.hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
    connection.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                        f'Sec-WebSocket-Accept: {accept}\r\n\r\n').encode())
    sock = Socket(connection)
    with LOCK:
        PLUGIN_SOCKETS.append(sock)
    sock.send(presence_frame())

    def read(count):
        data = b''
        while len(data) < count:
            chunk = connection.recv(count - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    try:
        while True:
            first, second = read(2)
            opcode, length = first & 0x0F, second & 0x7F
            if length == 126:
                length = struct.unpack('>H', read(2))[0]
            elif length == 127:
                length = struct.unpack('>Q', read(8))[0]
            mask = read(4) if second & 0x80 else b'\0\0\0\0'
            data = bytes(b ^ mask[i % 4] for i, b in enumerate(read(length)))
            if opcode == 8:
                connection.sendall(b'\x88\x00')
                return
            if opcode == 9:
                connection.sendall(bytes([0x8A, len(data)]) + data)
    except (ConnectionError, OSError):
        return
    finally:
        with LOCK:
            if sock in PLUGIN_SOCKETS:
                PLUGIN_SOCKETS.remove(sock)


# Bot Screen (HQ's display.* contract and its RFB 3.8 socket, as HQ's own screen fixture has them). POST
# /__fixture/screen steers it: {"reset": true}, {"mode": "linux" | "mac" | "off" | "missing" | "unsupported" |
# "blocked" | "unavailable" | "no-answer"}, {"paint": {"colour": [r, g, b], "how": "fill" | "raw" | "tight" |
# "palette" | "gradient" | "jpeg", "jpeg": base64, "size": [w, h]}} (sent as the next update), {"fail": {method:
# message}}, {"close": code}, {"drop": true} (the socket cut with no close frame), {"other_takes": true} (another
# viewer takes control), {"health": {...}}, {"plugin": "new" | "legacy" | "none"}; GET /__fixture/screen reads what
# it saw.
DISPLAY_NO_ANSWER = object()


def display_fresh():
    return {'mode': 'linux', 'size': [64, 48], 'colour': [32, 128, 64], 'how': 'fill', 'jpeg': '', 'revision': 1,
            'fail': {}, 'blocker': 'Screen sharing is off on this Mac. Choose Set up with Hermes to enable it',
            'plugin': 'new', 'health': {'control': True, 'locked': False, 'secure_input': False, 'events': True,
                                        'status': 200, 'delay_ms': 0, 'installed': True, 'ok': True, 'platform': 'darwin',
                                        'drift': [], 'enabled': True, 'blocker': None, 'helper': True, 'helper_ok': True,
                                        'tcc_screen': True, 'paused': False, 'capture_error': None},
            'calls': [], 'client': [], 'sockets': [], 'health_hits': {'new': 0, 'legacy': 0}, 'leases': {}, 'attach': [],
            'viewers': {}, 'tickets': {}, 'streams': [], 'lease_log': []}


SCREEN = display_fresh()


def display_hash(viewer):
    return hashlib.sha256(viewer.encode()).hexdigest()[:12]


def display_key(profile):
    return '/fixture/home' if profile == 'default' else '/fixture/home/profiles/' + profile


def display_lease(profile):
    return SCREEN['leases'].setdefault(profile, {'holder': 'agent', 'viewer_id': None, 'epoch': 1})


def display_public(entry):
    return {'holder': entry['holder'], 'viewer_id': None,
            'viewer_hash': display_hash(entry['viewer_id']) if entry['viewer_id'] else None,
            'since': 1797508800.0, 'epoch': entry['epoch'], 'reason': ''}


def display_set_lease(profile, holder, viewer, why):
    entry = display_lease(profile)
    entry.update(holder=holder, viewer_id=viewer, epoch=entry['epoch'] + 1)
    SCREEN['lease_log'].append({'holder': holder, 'viewer_id': viewer, 'why': why, 'epoch': entry['epoch']})
    view = display_public(entry)
    threading.Thread(target=broadcast, args=({'jsonrpc': '2.0', 'method': 'event', 'params': {
        'type': 'display.lease', 'payload': {'profile_key': display_key(profile), 'lease': view}}},), daemon=True).start()
    return view


def display_status(profile):
    mode = SCREEN['mode']
    w, h = SCREEN['size']
    answer = {'profile': profile, 'profile_key': display_key(profile), 'supported': True, 'installed': True, 'missing': [],
              'running': False, 'pid': None, 'display': None, 'socket': None, 'geometry': None, 'install_command': None,
              'browser': None, 'blocker': None, 'placement': 'gateway', 'image_switch': None,
              'lease': display_public(display_lease(profile))}
    if mode in ('mac', 'linux'):
        answer.update(running=True, pid=4242, display='This Mac' if mode == 'mac' else ':7', geometry=f'{w}x{h}')
    elif mode == 'missing':
        answer.update(installed=False, missing=['tigervnc-standalone-server'],
                      install_command='sudo apt-get install -y tigervnc-standalone-server xfce4')
    elif mode == 'unsupported':
        answer.update(supported=False, installed=False)
    elif mode == 'blocked':
        answer.update(display='This Mac', blocker=SCREEN['blocker'])
    elif mode == 'off':
        answer.update(placement='terminal:docker')
    return answer


DISPLAY_PARAMS = {'display.status': {'profile'}, 'display.start': {'profile'}, 'display.observe': {'profile', 'viewer_id'},
                  'display.lease.acquire': {'profile', 'viewer_id'},
                  'display.lease.release': {'profile', 'viewer_id', 'force'}}


def display_rpc(sock, method, params):
    with LOCK:
        SCREEN['calls'].append({'method': method, 'params': copy.deepcopy(params), 'conn': id(sock)})
        if set(params) - DISPLAY_PARAMS.get(method, set()):
            raise RpcError(4000, 'unknown params: ' + ', '.join(sorted(set(params) - DISPLAY_PARAMS.get(method, set()))))
        mode = SCREEN['mode']
        if mode == 'unavailable' or method not in DISPLAY_PARAMS:
            raise LookupError(method)
        if SCREEN['fail'].get(method):
            raise RpcError(5300, SCREEN['fail'][method])
        profile = params.get('profile') or 'default'
        if method == 'display.status':
            return DISPLAY_NO_ANSWER if mode == 'no-answer' else display_status(profile)
        if method == 'display.start':
            if mode == 'off':
                SCREEN['mode'] = 'linux'
            return display_status(profile)
        if method == 'display.observe':
            if mode not in ('mac', 'linux'):
                raise RpcError(5300, "this profile's Bot Desktop is not running; call display.start first")
            sent = params.get('viewer_id')
            kept = bool(sent) and SCREEN['viewers'].get(sent) == id(sock)
            viewer = sent if kept else 'v_' + secrets.token_hex(8)
            SCREEN['viewers'][viewer] = id(sock)
            ticket = secrets.token_urlsafe(12)
            SCREEN['tickets'][ticket] = {'viewer': viewer, 'profile': profile, 'used': False}
            return dict(display_status(profile), ticket=ticket, path='/api/display/ws', viewer_id=viewer)
        viewer = params.get('viewer_id')
        entry = display_lease(profile)
        if method == 'display.lease.acquire':
            if not viewer:
                raise RpcError(5300, 'viewer_id required')
            if SCREEN['viewers'].get(viewer) != id(sock):
                raise RpcError(5300, 'viewer_id was not minted for this connection; call display.observe first',
                               {'code': 'viewer_mismatch'})
            previous = entry['viewer_id'] if entry['holder'] == 'human' else None
            victims = [st for st in SCREEN['streams'] if previous and st.viewer == previous and previous != viewer]
            view = display_set_lease(profile, 'human', viewer, 'acquire')
            for st in victims:
                st.close(4000, 'control-taken')
            return {'lease': view}
        force = params.get('force') is True
        if viewer:
            if not force and SCREEN['viewers'].get(viewer) != id(sock):
                raise RpcError(5300, 'viewer_id was not minted for this connection; call display.observe first',
                               {'code': 'viewer_mismatch'})
            if entry['holder'] == 'human' and entry['viewer_id'] == viewer:
                return {'lease': display_set_lease(profile, 'agent', None, 'release')}
            return {'lease': display_public(entry)}
        if entry['holder'] == 'human':
            if not force:
                raise RpcError(5300, 'a human viewer holds control; pass force to release it', {'code': 'viewer_mismatch'})
            return {'lease': display_set_lease(profile, 'agent', None, 'force release')}
        return {'lease': display_public(entry)}


def tight_compact(n):
    out = bytearray([n & 0x7F])
    if n > 0x7F:
        out[0] |= 0x80
        out.append((n >> 7) & 0x7F)
        if n > 0x3FFF:
            out[1] |= 0x80
            out.append((n >> 14) & 0xFF)
    return bytes(out)


class DisplayStream:
    """One viewer's RFB stream: the handshake, the client's messages, and updates sent only when asked for."""

    def __init__(self, connection, viewer, profile):
        self.connection = connection
        self.viewer = viewer
        self.profile = profile
        self.lock = threading.Lock()
        self.buffer = b''
        self.closed = False
        self.pending = False
        self.sent_revision = 0
        self.zlib = [zlib.compressobj(2) for _ in range(4)]
        self.record = {'viewer_hash': display_hash(viewer), 'close': None, 'updates': 0, 'open': True}

    def frame(self, opcode, payload):
        n = len(payload)
        head = bytes([0x80 | opcode, n]) if n < 126 else (bytes([0x80 | opcode, 126]) + struct.pack('>H', n) if n < 65536
                                                          else bytes([0x80 | opcode, 127]) + struct.pack('>Q', n))
        with self.lock:
            if not self.closed:
                self.connection.sendall(head + payload)

    def send(self, data):
        # The bridge forwards in chunks that don't line up with RFB messages.
        for at in range(0, len(data), 7000):
            self.frame(2, data[at:at + 7000])

    def close(self, code, reason=''):
        try:
            self.frame(8, struct.pack('>H', code) + reason.encode())
        except OSError:
            pass
        with self.lock:
            self.closed = True

    def cut(self):
        with self.lock:
            self.closed = True
        try:
            self.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass

    def take(self, n):
        while len(self.buffer) < n:
            first, second = self.read(2)
            opcode, length = first & 0x0F, second & 0x7F
            if length == 126:
                length = struct.unpack('>H', self.read(2))[0]
            elif length == 127:
                length = struct.unpack('>Q', self.read(8))[0]
            mask = self.read(4) if second & 0x80 else b'\0\0\0\0'
            data = bytes(b ^ mask[i % 4] for i, b in enumerate(self.read(length)))
            if opcode == 8:
                code = struct.unpack('>H', data[:2])[0] if len(data) >= 2 else None
                raise EOFError(code)
            if opcode == 9:
                self.frame(10, data)
                continue
            if opcode == 1:
                raise EOFError('text')
            self.buffer += data
        out, self.buffer = self.buffer[:n], self.buffer[n:]
        return out

    def read(self, count):
        data = b''
        while len(data) < count:
            chunk = self.connection.recv(count - len(data))
            if not chunk:
                raise EOFError(None)
            data += chunk
        return data

    def picture(self):
        with LOCK:
            w, h = SCREEN['size']
            r, g, b = SCREEN['colour']
            how = SCREEN['how']
            jpeg = base64.b64decode(SCREEN['jpeg']) if SCREEN['jpeg'] else b''
            revision = SCREEN['revision']
        rect = lambda x, y, rw, rh, enc: struct.pack('>HHHHi', x, y, rw, rh, enc)
        if how == 'raw':
            body = rect(0, 0, w, h, 0) + bytes([b, g, r, 0]) * (w * h)
        elif how == 'tight':
            pixels = bytes([r, g, b]) * (w * h)
            packed = self.zlib[0].compress(pixels) + self.zlib[0].flush(zlib.Z_SYNC_FLUSH)
            body = rect(0, 0, w, h, 7) + bytes([0x00]) + tight_compact(len(packed)) + packed
        elif how == 'palette':
            # Two colours: the left half the colour, the right half white.
            row = bytearray()
            for byte_at in range((w + 7) // 8):
                bits = 0
                for bit in range(8):
                    col = byte_at * 8 + bit
                    bits = (bits << 1) | (1 if col >= w // 2 else 0)
                row.append(bits)
            data = bytes(row) * h
            packed = self.zlib[1].compress(data) + self.zlib[1].flush(zlib.Z_SYNC_FLUSH)
            body = (rect(0, 0, w, h, 7) + bytes([0x40 | 0x10, 1, 1]) + bytes([r, g, b, 255, 255, 255])
                    + tight_compact(len(packed)) + packed)
        elif how == 'gradient':
            out = bytearray()
            for y in range(h):
                for x in range(w):
                    for c in range(3):
                        out.append(0 if (x or y) else (r, g, b)[c])   # the same colour everywhere
            packed = self.zlib[2].compress(bytes(out)) + self.zlib[2].flush(zlib.Z_SYNC_FLUSH)
            body = rect(0, 0, w, h, 7) + bytes([0x40 | 0x20, 2]) + tight_compact(len(packed)) + packed
        elif how == 'jpeg' and jpeg:
            body = rect(0, 0, w, h, 7) + bytes([0x90]) + tight_compact(len(jpeg)) + jpeg
        else:
            body = rect(0, 0, w, h, 7) + bytes([0x80, r, g, b])
        return revision, struct.pack('>BBH', 0, 0, 1) + body

    def push(self, full=False):
        with LOCK:
            revision = SCREEN['revision']
        if not full and (not self.pending or revision == self.sent_revision):
            return
        self.pending = False
        revision, data = self.picture()
        if self.sent_revision and self.size != tuple(SCREEN['size']):
            w, h = SCREEN['size']
            data = struct.pack('>BBH', 0, 0, 1) + struct.pack('>HHHHi', 0, 0, w, h, -223) + data[4:]
            data = data[:2] + struct.pack('>H', 2) + data[4:]
        self.size = tuple(SCREEN['size'])
        self.sent_revision = revision
        self.record['updates'] += 1
        self.send(data)

    def run(self):
        self.send(b'RFB 003.008\n')
        self.take(12)
        self.send(bytes([1, 1]))
        if self.take(1) != b'\x01':
            return self.close(1003)
        self.send(struct.pack('>I', 0))
        self.take(1)
        with LOCK:
            w, h = SCREEN['size']
            name = b'This Mac' if SCREEN['mode'] == 'mac' else b'fixture'
        self.size = (w, h)
        self.send(struct.pack('>HHBBBBHHHBBBxxxI', w, h, 32, 24, 0, 1, 255, 255, 255, 16, 8, 0, len(name)) + name)
        while True:
            kind = self.take(1)[0]
            item = {'type': kind}
            if kind == 0:
                self.take(19)
            elif kind == 2:
                count = struct.unpack('>xH', self.take(3))[0]
                item['encodings'] = list(struct.unpack('>%di' % count, self.take(4 * count)))
            elif kind == 3:
                incremental = self.take(9)[0]
                item['incremental'] = incremental
                self.pending = True
                self.push(full=not incremental)
            elif kind == 4:
                down, keysym = struct.unpack('>BxxI', self.take(7))
                item.update(down=down, keysym=keysym)
            elif kind == 5:
                mask, x, y = struct.unpack('>BHH', self.take(5))
                item.update(mask=mask, x=x, y=y)
            elif kind == 6:
                length = struct.unpack('>xxxI', self.take(7))[0]
                item['text'] = self.take(length).decode('latin-1')
            else:
                return self.close(1003)
            with LOCK:
                entry = display_lease(self.profile)
                holds = entry['holder'] == 'human' and entry['viewer_id'] == self.viewer
                if kind in (4, 5, 6) and not holds:
                    item['dropped'] = True
                if kind != 3:
                    SCREEN['client'].append(item)


def display_websocket(connection, key, query):
    accept = auth.base64.b64encode(auth.hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
    connection.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                        f'Sec-WebSocket-Accept: {accept}\r\n\r\n').encode())
    with LOCK:
        ticket = SCREEN['tickets'].get(query.get('display_ticket', ''))
        ok = ticket is not None and not ticket['used'] and set(query) == {'display_ticket'}
        if ok:
            ticket['used'] = True
        stream = DisplayStream(connection, ticket['viewer'] if ok else '', ticket['profile'] if ok else 'default')
        if ok:
            SCREEN['streams'].append(stream)
            SCREEN['sockets'].append(stream.record)
    if not ok:
        stream.close(4401, 'ticket')
        return
    code = None
    try:
        stream.run()
    except EOFError as end:
        code = end.args[0] if end.args else None
    except OSError:
        pass
    finally:
        with LOCK:
            stream.record['close'] = code
            stream.record['open'] = False
            if stream in SCREEN['streams']:
                SCREEN['streams'].remove(stream)
            entry = display_lease(stream.profile)
            # Only a close with 1000 or 1001 gives control back; a dropped link keeps it.
            if code in (1000, 1001) and entry['holder'] == 'human' and entry['viewer_id'] == stream.viewer:
                display_set_lease(stream.profile, 'agent', None, 'closed')


def display_answer():
    with LOCK:
        return {k: copy.deepcopy(v) for k, v in SCREEN.items() if k not in ('streams', 'viewers', 'tickets')} | {
            'lease': {p: display_public(e) for p, e in SCREEN['leases'].items()},
            'open_streams': len(SCREEN['streams'])}


def display_fixture(body):
    actions = []
    with LOCK:
        if body.get('reset'):
            for st in SCREEN['streams']:
                actions.append(('cut', st))
            SCREEN.clear()
            SCREEN.update(display_fresh())
        for key_ in ('mode', 'fail', 'plugin', 'blocker'):
            if key_ in body:
                SCREEN[key_] = body[key_]
        if 'health' in body:
            SCREEN['health'].update(body['health'])
        if 'paint' in body:
            paint = body['paint']
            if 'colour' in paint:
                SCREEN['colour'] = paint['colour']
            if 'how' in paint:
                SCREEN['how'] = paint['how']
            if 'jpeg' in paint:
                SCREEN['jpeg'] = paint['jpeg']
            if 'size' in paint:
                SCREEN['size'] = paint['size']
            SCREEN['revision'] += 1
            for st in SCREEN['streams']:
                actions.append(('push', st))
        if 'close' in body:
            for st in SCREEN['streams']:
                actions.append(('close', st, int(body['close'])))
        if body.get('drop'):
            for st in SCREEN['streams']:
                actions.append(('cut', st))
        if body.get('other_takes'):
            profile = body.get('profile') or 'default'
            entry = display_lease(profile)
            victims = [st for st in SCREEN['streams'] if entry['holder'] == 'human' and st.viewer == entry['viewer_id']]
            display_set_lease(profile, 'human', 'v_other' + secrets.token_hex(4), 'acquire')
            for st in victims:
                actions.append(('close', st, 4000))
        if 'status_event' in body:
            profile = body['status_event'] or 'default'
            status = display_status(profile)
            actions.append(('broadcast', {'jsonrpc': '2.0', 'method': 'event',
                                          'params': {'type': 'display.status', 'payload': status}}))
    for action in actions:
        try:
            if action[0] == 'push':
                action[1].push()
            elif action[0] == 'close':
                action[1].close(action[2], 'control-taken' if action[2] == 4000 else '')
            elif action[0] == 'cut':
                action[1].cut()
            elif action[0] == 'broadcast':
                broadcast(action[1])
        except OSError:
            pass
    return display_answer()



def live_stt_websocket(connection, key, query):
    accept = auth.base64.b64encode(auth.hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
    connection.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                        f'Sec-WebSocket-Accept: {accept}\r\n\r\n').encode())
    sock = Socket(connection)
    with LOCK:
        LIVE_STT['opens'] += 1
        LIVE_STT['bytes'] = 0
        mode, words = LIVE_STT['mode'], LIVE_STT['transcript'].split()

    def read(count):
        data = b''
        while len(data) < count:
            chunk = connection.recv(count - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    pieces = 0
    try:
        if mode == 'unsupported':
            sock.send({'type': 'error', 'message': 'This Speech to Text provider has no live streaming.'})
        while True:
            first, second = read(2)
            opcode, length = first & 0x0F, second & 0x7F
            if length == 126:
                length = struct.unpack('>H', read(2))[0]
            elif length == 127:
                length = struct.unpack('>Q', read(8))[0]
            mask = read(4) if second & 0x80 else b'\0\0\0\0'
            data = bytes(b ^ mask[i % 4] for i, b in enumerate(read(length)))
            if opcode == 8:
                connection.sendall(b'\x88\x00')
                return
            if opcode == 2:
                pieces += 1
                with LOCK:
                    LIVE_STT['bytes'] += len(data)
                if mode == 'drop':
                    connection.close()
                    return
                if mode in ('ok', 'silent'):
                    sock.send({'type': 'partial', 'text': ' '.join(words[:min(len(words), pieces)])})
                continue
            if opcode == 1:
                frame = json.loads(data)
                if 'sample_rate' in frame:
                    with LOCK:
                        LIVE_STT['hello'] = frame
                if frame.get('eos'):
                    with LOCK:
                        LIVE_STT['eos'] += 1
                    if mode == 'ok':
                        sock.send({'type': 'final', 'transcript': ' '.join(words), 'provider': 'fake'})
    except (ConnectionError, OSError, ValueError):
        return

def grok_websocket(connection, key, protocol):
    accept = auth.base64.b64encode(auth.hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
    head = ('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
            f'Sec-WebSocket-Accept: {accept}\r\n')
    if protocol:
        head += f'Sec-WebSocket-Protocol: {protocol}\r\n'
    connection.sendall((head + '\r\n').encode())
    sock = Socket(connection)
    with LOCK:
        GROK['opens'] += 1
        GROK['protocol'] = protocol
        GROK['seed'] = []
        mode, request = GROK['mode'], GROK['request']

    def read(count):
        data = b''
        while len(data) < count:
            chunk = connection.recv(count - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    asked = False
    try:
        sock.send({'type': 'session.created', 'session': {'id': 'sess_1'}})
        while True:
            first, second = read(2)
            opcode, length = first & 0x0F, second & 0x7F
            if length == 126:
                length = struct.unpack('>H', read(2))[0]
            elif length == 127:
                length = struct.unpack('>Q', read(8))[0]
            mask = read(4) if second & 0x80 else b'\0\0\0\0'
            data = bytes(b ^ mask[i % 4] for i, b in enumerate(read(length)))
            if opcode == 8:
                connection.sendall(b'\x88\x00')
                return
            if opcode != 1:
                continue
            event = json.loads(data)
            kind = event.get('type')
            if kind == 'session.update':
                with LOCK:
                    GROK['setup'] = event['session']
                if mode == 'refuse':
                    sock.send({'type': 'error', 'error': {'message': 'Invalid voice', 'type': 'invalid_request_error'}})
                    continue
                sock.send({'type': 'session.updated', 'session': event['session']})
                if mode == 'drop':
                    connection.close()
                    return
            elif kind == 'conversation.item.create':
                item = event['item']
                with LOCK:
                    if item.get('type') == 'function_call_output':
                        GROK['outputs'].append({'call_id': item['call_id'], **json.loads(item['output'])})
                    elif GROK['setup'] is not None and not asked:
                        GROK['seed'].append(item)
                    else:
                        GROK['news'].append(item['content'][0]['text'])
            elif kind == 'input_audio_buffer.append':
                with LOCK:
                    GROK['appends'] += 1
                if not asked:
                    asked = True
                    sock.send({'type': 'input_audio_buffer.speech_started'})
                    half = len(request) // 2
                    sock.send({'type': 'conversation.item.input_audio_transcription.delta', 'item_id': 'in_1', 'delta': request[:half]})
                    sock.send({'type': 'conversation.item.input_audio_transcription.completed', 'item_id': 'in_1', 'transcript': request})
                    sock.send({'type': 'response.created'})
                    sock.send({'type': 'response.output_audio_transcript.delta', 'delta': 'Let me look.'})
                    sock.send({'type': 'response.function_call_arguments.done', 'call_id': 'call_1', 'name': 'ask_agent',
                               'arguments': json.dumps({'request': request})})
                    sock.send({'type': 'response.done'})
            elif kind == 'response.create':
                with LOCK:
                    GROK['responses'] += 1
                    said = GROK['outputs'][-1].get('answer', '') if GROK['outputs'] else ''
                sock.send({'type': 'response.created'})
                sock.send({'type': 'response.output_audio_transcript.delta', 'delta': said or 'Here is the news.'})
                sock.send({'type': 'response.output_audio.delta', 'delta': auth.base64.b64encode(b'\0' * 4800).decode()})
                sock.send({'type': 'response.done'})
            elif kind == 'response.cancel':
                with LOCK:
                    GROK['cancels'] += 1
                sock.send({'type': 'error', 'error': {'message': 'Cancellation failed: no active response found',
                                                      'code': 'response_cancel_not_active'}})
    except (ConnectionError, OSError, ValueError):
        return

def display_health(route):
    with LOCK:
        plugin = SCREEN['plugin']
        if plugin == 'none' or (plugin == 'legacy' and route == 'new') or (plugin == 'new' and route == 'legacy'):
            return None
        h = dict(SCREEN['health'])
    if int(h.get('delay_ms') or 0):
        time.sleep(int(h['delay_ms']) / 1000.0)
    with LOCK:
        SCREEN['health_hits'][route] += 1
    if int(h.get('status', 200)) != 200:
        return int(h['status']), {'detail': 'health failed'}
    answer = {'ok': bool(h.get('ok', True)), 'installed': bool(h.get('installed', True)),
              'platform': h.get('platform', 'darwin'), 'drift': list(h.get('drift') or []),
              'enabled': bool(h.get('enabled', True)), 'control': bool(h.get('control', True)),
              'profiles': None, 'blocker': h.get('blocker'),
              'legacy_plugin_loaded': False, 'legacy_app': False}
    if h.get('helper', True):
        answer['helper'] = {'ok': bool(h.get('helper_ok', True)),
                            'running': bool(h.get('helper_ok', True)),
                            'tcc': {'screen': bool(h.get('tcc_screen', True)),
                                    'events': bool(h.get('events', True))},
                            'locked': bool(h.get('locked', False)),
                            'secure_input': bool(h.get('secure_input', False)),
                            'paused': bool(h.get('paused', False)),
                            'capture_error': h.get('capture_error')}
    return answer


def websocket(connection, key):
    accept = auth.base64.b64encode(auth.hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
    connection.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                        f'Sec-WebSocket-Accept: {accept}\r\n\r\n').encode())
    sock = Socket(connection)
    with LOCK:
        SOCKETS.append(sock)

    def read(count):
        data = b''
        while len(data) < count:
            chunk = connection.recv(count - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    try:
        sock.send({'jsonrpc': '2.0', 'method': 'event', 'params': {'type': 'gateway.ready', 'payload': {'heartbeat': True}}})
        while True:
            fragments = bytearray()
            msg_opcode = None
            while True:
                first, second = read(2)
                fin = bool(first & 0x80)
                opcode, length = first & 0x0F, second & 0x7F
                if length == 126:
                    length = struct.unpack('>H', read(2))[0]
                elif length == 127:
                    length = struct.unpack('>Q', read(8))[0]
                mask = read(4) if second & 0x80 else b'\0\0\0\0'
                data = bytes(b ^ mask[i % 4] for i, b in enumerate(read(length)))
                if opcode == 8:
                    connection.sendall(b'\x88\x00')
                    return
                if opcode == 9:
                    connection.sendall(bytes([0x8A, len(data)]) + data)
                    continue
                if opcode == 10:
                    continue
                if opcode in (1, 2):
                    fragments = bytearray(data)
                    msg_opcode = opcode
                elif opcode == 0:
                    fragments.extend(data)
                else:
                    continue
                if fin:
                    opcode, data = msg_opcode, bytes(fragments)
                    break
            try:
                frame = json.loads(data)
            except ValueError:
                continue
            if not isinstance(frame, dict):
                continue
            if 'method' not in frame and 'id' in frame:
                # The answer to a server request: settle the question, prompt or approval it belongs to.
                with LOCK:
                    asked = ASKS.get(frame['id'])
                if asked is not None:
                    if isinstance(frame.get('result'), dict):
                        result = frame['result']
                        outcome = ({'answers': dict(asked.locks), 'outcome': 'cancelled'} if asked.method == 'clarify'
                                   and 'answers' not in result else result.get('answers', result.get('value')))
                        settle_ask(asked, outcome, 'response')
                    elif isinstance(frame.get('error'), dict):
                        with LOCK:
                            STATE['errors'].append({'method': asked.method, 'code': frame['error'].get('code'),
                                                    'message': frame['error'].get('message')})
                        if frame['error'].get('code') != 4404:   # a 4404 is one client's decline, not an answer
                            settle_ask(asked, None, 'error %s' % frame['error'].get('code'))
                    continue
                with LOCK:
                    entry = next((e for e in QUEUE.values() if e.srq == frame['id']), None)
                if entry is not None and isinstance(frame.get('result'), dict):
                    settle(entry, frame['result'].get('choice') or 'deny', 'server-request')
                continue
            if 'id' not in frame:
                continue
            answer = {'jsonrpc': '2.0', 'id': frame['id']}
            try:
                result = rpc(sock, frame['method'], frame.get('params') or {})
                if result is DISPLAY_NO_ANSWER:
                    continue
                answer['result'] = result
            except LookupError:
                answer['error'] = {'code': -32601, 'message': 'not in this fake gateway'}
            except RpcError as error:
                answer['error'] = {'code': error.code, 'message': str(error)}
                if error.data:
                    answer['error']['data'] = error.data
            except ValueError as error:
                answer['error'] = {'code': 4000, 'message': str(error)}
            sock.send(answer)
    except (ConnectionError, OSError):
        return
    finally:
        with LOCK:
            if sock in SOCKETS:
                SOCKETS.remove(sock)


auth.websocket = websocket


def handler(gateway):
    base = auth.handler(gateway)

    class Handler(base):
        def session(self):
            auth = self.headers.get('Authorization') or ''
            if NOUS['on'] and auth.startswith('Bearer '):
                with LOCK:
                    good = NOUS['access'].get(auth[7:], 0) > time.time()
                    if good:
                        NOUS['bearer_reads'] += 1
                return good
            return super().session()

        def body_json(self):
            try:
                return json.loads(self.rfile.read(int(self.headers.get('Content-Length') or 0)) or b'{}')
            except ValueError:
                return {}

        def multipart(self):
            # name -> (filename, bytes), enough of RFC 7578 for what Qt's QHttpMultiPart sends.
            kind = self.headers.get('Content-Type') or ''
            boundary = kind.split('boundary=', 1)[-1].strip('"').encode()
            body = self.rfile.read(int(self.headers.get('Content-Length') or 0))
            fields = {}
            for chunk in body.split(b'--' + boundary)[1:]:
                if chunk.startswith(b'--'):
                    break
                head, _, data = chunk.lstrip(b'\r\n').partition(b'\r\n\r\n')
                disposition = next((line for line in head.decode().split('\r\n')
                                    if line.lower().startswith('content-disposition')), '')
                name = filename = ''
                for part in disposition.split(';'):
                    key, _, value = part.strip().partition('=')
                    if key == 'name':
                        name = value.strip('"')
                    elif key == 'filename':
                        filename = value.strip('"')
                fields[name] = (filename, data[:-2] if data.endswith(b'\r\n') else data)
            return fields

        def fenced(self, chat, identity):
            # None when the edit may go; else the refusal, as Hermes 0.22.3 answers it.
            if not FENCE['on']:
                return None
            if identity.get('request_id') is None or identity.get('expected_revision') is None:
                FENCE['refused'] += 1
                return {'detail': 'client_upgrade_required: this app is out of sync (different versions) '
                                  'with the Hermes backend; update the app to edit sessions'}
            if FENCE['conflict'] > 0:
                FENCE['conflict'] -= 1
                chat['revision'] = chat.get('revision', 0) + 1
                return {'detail': 'revision_conflict'}
            if str(identity['expected_revision']) != str(chat.get('revision', 0)) or str(identity.get('expected_generation')) != '1':
                return {'detail': 'revision_conflict'}
            chat['revision'] = chat.get('revision', 0) + 1
            FENCE['accepted'] += 1
            return None

        def push_tasks(self, verb, path):
            body = self.body_json() if verb in ('POST', 'PATCH', 'PUT') or int(self.headers.get('Content-Length') or 0) else {}
            if not self.session():
                return self.reply(401, {'detail': 'unauthorized'})
            query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
            with LOCK:
                status, answer = push_rest(verb, path, query, body or {})
            return self.reply(status, answer)

        def do_PATCH(self):
            path = self.path.split('?')[0]
            if path.startswith('/api/plugins/hermes-hq-gbrain/'):
                return self.gbrain('PATCH', path, self.body_json())
            if path.startswith('/api/plugins/hermes-hq-push/tasks') or path.startswith('/api/plugins/hermes-hq-push/goals'):
                return self.push_tasks('PATCH', path)
            if is_profiles_path(path):
                return self.profiles('PATCH', path, self.body_json())
            if is_providers_path(path):
                return self.providers('PATCH', path, self.body_json())
            if path.startswith('/api/plugins/kanban/'):
                return self.kanban('PATCH', path, self.body_json())
            if not path.startswith('/api/sessions/'):
                return self.reply(404, {'detail': 'Not found'})
            if not self.session():
                return self.reply(401, {'detail': 'unauthorized'})
            stored = unquote(path[len('/api/sessions/'):])
            body = self.body_json()
            with LOCK:
                chat = CHATS.get(stored)
                if chat is None:
                    return self.reply(404, {'detail': 'Session not found'})
                if not set(body) - {'profile', 'request_id', 'expected_revision', 'expected_generation'}:
                    return self.reply(400, {'detail': 'Nothing to update'})
                refused = self.fenced(chat, body)
                if refused:
                    return self.reply(409, refused)
                STATE['session_edits'].append(dict(body, id=stored, method='PATCH'))
                for key in ('pinned', 'archived', 'unread', 'hidden'):
                    if key in body:
                        chat[key] = bool(body[key])
                answer = {'ok': True}
                if 'project_membership' in body:
                    chat['project_id'] = body['project_membership']
                if 'title' in body:
                    chat['title'] = (body['title'] or '').strip() or None
                    answer['title'] = chat['title'] or ''
                if 'unread' in body:
                    answer['unread'] = chat['unread']
            return self.reply(200, answer)

        def do_DELETE(self):
            path = self.path.split('?')[0]
            if path.startswith('/api/plugins/hermes-hq-push/tasks') or path.startswith('/api/plugins/hermes-hq-push/goals'):
                return self.push_tasks('DELETE', path)
            if is_profiles_path(path):
                self.rfile.read(int(self.headers.get('Content-Length') or 0))
                return self.profiles('DELETE', path)
            if is_providers_path(path):
                return self.providers('DELETE', path, self.body_json() if int(self.headers.get('Content-Length') or 0) else {})
            if path.startswith('/api/webhooks/'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                name = unquote(path[len('/api/webhooks/'):])
                with LOCK:
                    STATE['webhook_writes'].append({'path': path, 'body': None})
                    before = len(WEBHOOKS['subscriptions'])
                    WEBHOOKS['subscriptions'] = [sub for sub in WEBHOOKS['subscriptions'] if sub['name'] != name]
                    if len(WEBHOOKS['subscriptions']) == before:
                        return self.reply(404, {'detail': 'not found'})
                return self.reply(200, {'ok': True})
            if path.startswith('/api/cron/jobs/'):
                self.rfile.read(int(self.headers.get('Content-Length') or 0))
                return self.cron('DELETE', path)
            if path.startswith('/api/plugins/kanban/'):
                self.rfile.read(int(self.headers.get('Content-Length') or 0))
                return self.kanban('DELETE', path)
            if path.startswith('/api/sessions/'):
                self.rfile.read(int(self.headers.get('Content-Length') or 0))   # whatever came with it, so the next request reads clean
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                stored = unquote(path[len('/api/sessions/'):])
                identity = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                with LOCK:
                    if stored not in CHATS or stored == BOT_CHAT:
                        return self.reply(404, {'detail': 'Session not found'})
                    refused = self.fenced(CHATS[stored], identity)
                    if refused:
                        return self.reply(409, refused)
                    del CHATS[stored]
                    STATE['session_edits'].append({'id': stored, 'method': 'DELETE'})
                return self.reply(200, {'ok': True})
            if path != '/api/files':
                return self.reply(404, {'detail': 'Not found'})
            if not self.session():
                return self.reply(401, {'detail': 'unauthorized'})
            payload = self.body_json()
            target = (payload.get('path') or '').rstrip('/')
            with LOCK:
                STATE['deleted'].append({'path': target, 'recursive': payload.get('recursive')})
                gone = [name for name in FILES if name == target or (payload.get('recursive') and name.startswith(target + '/'))]
                for name in gone:
                    del FILES[name]
            return self.reply(200, {'ok': True, 'deleted': len(gone)})

        def delegation(self, verb, path, body=None):
            if not self.session():
                return self.reply(401, {'detail': 'unauthorized'})
            profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
            with LOCK:
                status, answer = delegation_rest(verb, path, profile, body or {})
            return self.reply(status, answer)

        def providers(self, verb, path, body=None):
            if not self.session():
                return self.reply(401, {'detail': 'unauthorized'})
            profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
            with LOCK:
                status, answer = providers_rest(verb, path, body or {}, profile)
            return self.reply(status, answer)

        def profiles(self, verb, path, body=None):
            if not self.session():
                return self.reply(401, {'detail': 'unauthorized'})
            with LOCK:
                status, answer = profiles_rest(verb, path, body or {})
            return self.reply(status, answer)

        def cron(self, verb, path, body=None):
            if not self.session():
                return self.reply(401, {'detail': 'unauthorized'})
            query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
            status, answer = cron_rest(verb, path, query, body)
            return self.reply(status, answer)

        def gbrain(self, verb, path, body=None):
            if not self.session():
                return self.reply(401, {'detail': 'unauthorized'})
            query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
            with LOCK:
                status, answer = gbrain_rest(verb, path, query, body)
            return self.reply(status, answer)

        def kanban(self, verb, path, body=None):
            if not self.session():
                return self.reply(401, {'detail': 'unauthorized'})
            query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
            status, answer = kanban_rest(verb, path, query, body)
            return self.reply(status, answer)

        def do_PUT(self):
            path = self.path.split('?')[0]
            if path.startswith('/api/plugins/hermes-hq-push/device-access/'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                device = path.rsplit('/', 1)[1]
                body = self.body_json()
                with LOCK:
                    DEVICE['shares'][device] = {'access': body.get('access', {}), 'name': body.get('name', ''),
                                                'platform': body.get('platform', '')}
                return self.reply(200, {'ok': True, 'access': body.get('access', {})})
            if path in ('/api/plugins/hermes-hq-push/shopping/cards', '/api/plugins/hermes-hq-push/travel/cards',
                        '/api/plugins/hermes-hq-push/drafts/cards', '/api/plugins/hermes-hq-push/asks/cards'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    SHOPPING['travel_told' if 'travel' in path else 'draft_told' if 'drafts' in path
                             else 'ask_told' if 'asks' in path else 'told'] += 1
                return self.reply(200, {'ok': True})
            if path == '/api/config':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                body = self.body_json()
                if set(body) != {'config'} or not isinstance(body.get('config'), dict):
                    return self.reply(400, {'detail': 'body must be {"config": {...}}'})
                patch = body['config']
                with LOCK:
                    STATE['config_puts'].append(copy.deepcopy(patch))
                    if VOICE_CONFIG['put_fail']:
                        return self.reply(500, {'detail': VOICE_CONFIG['put_fail']})
                    stt = dict(patch.get('stt') or {})
                    if 'enabled' in stt:
                        STT['enabled'] = bool(stt.pop('enabled'))
                    deep_merge(VOICE_CONFIG['stt'], stt)
                    deep_merge(VOICE_CONFIG['tts'], patch.get('tts') or {})
                    VOICE.update(patch.get('voice') or {})
                return self.reply(200, {'ok': True})
            if path.startswith('/api/plugins/hermes-hq-push/tasks') or path.startswith('/api/plugins/hermes-hq-push/goals'):
                return self.push_tasks('PUT', path)
            if is_profiles_path(path):
                return self.profiles('PUT', path, self.body_json())
            if is_providers_path(path):
                return self.providers('PUT', path, self.body_json())
            if is_delegation_path(path):
                return self.delegation('PUT', path, self.body_json())
            if path.startswith('/api/messaging/platforms/'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                ident = unquote(path[len('/api/messaging/platforms/'):])
                body = self.body_json()
                with LOCK:
                    STATE['messaging_writes'].append({'profile': profile, 'id': ident, 'body': body})
                    if set(body) - {'enabled', 'env', 'clear_env'}:
                        return self.reply(422, {'detail': 'unknown field'})
                    for platform in MESSAGING.get(profile, []):
                        if platform['id'] != ident:
                            continue
                        if 'enabled' in body:
                            platform['enabled'] = bool(body['enabled'])
                        for var in platform['env_vars']:
                            if var['key'] in body.get('env', {}):
                                var['is_set'] = True
                                var['redacted_value'] = body['env'][var['key']][:3] + '…'
                                platform['configured'] = True
                            if var['key'] in body.get('clear_env', []):
                                var['is_set'] = False
                                var.pop('redacted_value', None)
                        return self.reply(200, {'ok': True, 'hot_served': False})
                return self.reply(404, {'detail': 'Unknown platform'})
            if path.startswith('/api/webhooks/') and path.endswith('/enabled'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                name = unquote(path[len('/api/webhooks/'):-len('/enabled')])
                body = self.body_json()
                with LOCK:
                    STATE['webhook_writes'].append({'path': path, 'body': body})
                    for sub in WEBHOOKS['subscriptions']:
                        if sub['name'] == name:
                            sub['enabled'] = bool(body.get('enabled'))
                            return self.reply(200, {'ok': True, 'name': name, 'enabled': sub['enabled']})
                return self.reply(404, {'detail': 'not found'})
            if path.startswith('/api/cron/jobs/'):
                return self.cron('PUT', path, self.body_json())
            if (path.startswith('/api/tools/toolsets/') and (path.endswith('/provider') or path.endswith('/model'))) \
                    or path == '/api/tools/terminal/backend':
                if not self.session():
                    self.body_json()
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                profile = query.get('profile', 'default')
                body = self.body_json()
                status, answer = toolset_rest('PUT', path, profile, query, body)
                return self.reply(status, answer)
            if path == '/api/skills/toggle' or path.startswith('/api/tools/toolsets/') or \
                    (path.startswith('/api/mcp/servers/') and path.endswith('/enabled')):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                body = self.body_json()
                if path == '/api/skills/toggle':
                    kind, name, rows = 'skill', body.get('name'), 'skills'
                elif path.startswith('/api/tools/toolsets/'):
                    kind, name, rows = 'toolset', unquote(path[len('/api/tools/toolsets/'):]), 'toolsets'
                else:
                    kind, name, rows = 'server', unquote(path[len('/api/mcp/servers/'):-len('/enabled')]), 'servers'
                with LOCK:
                    STATE['cap_writes'].append({'kind': kind, 'name': name, 'profile': profile, 'enabled': body.get('enabled')})
                    refused = caps_refused(profile, name)
                    if refused:
                        return self.reply(refused[0], {'detail': refused[1]})
                    for row in caps_of(profile)[rows]:
                        if row.get('name') == name:
                            row['enabled'] = bool(body.get('enabled'))
                            if kind == 'server':
                                row['status'] = 'ok' if row['enabled'] else 'off'
                            return self.reply(200, {'ok': True, 'name': name, 'enabled': row['enabled']})
                    return self.reply(404, {'detail': f'{name} not found'})
            self.rfile.read(int(self.headers.get('Content-Length') or 0))
            return self.reply(404, {'detail': 'Not found'})

        def mint(self):
            access, refresh = secrets.token_urlsafe(24), secrets.token_urlsafe(24)
            NOUS['access'][access] = time.time() + NOUS['ttl']
            NOUS['refresh'][refresh] = time.time() + 24 * 3600
            return {'access_token': access, 'refresh_token': refresh, 'token_type': 'Bearer',
                    'expires_at': int(time.time() + NOUS['ttl']), 'provider': 'nous', 'user_id': NOUS['user']}

        def do_POST(self):
            path = self.path.split('?')[0]
            # The push add-on's pull request status for coding chats (session_pr_status): POST /__fixture/prs seeds
            # {"<profile>/<id>": answer} and "off": true for an add-on without the route (501).
            if path == '/__fixture/device':
                with LOCK:
                    for request in self.body_json().get('requests', []):
                        DEVICE['seq'] += 1
                        DEVICE['waiting'].append(dict({'id': '%032x' % DEVICE['seq'], 'args': {}, 'profile': 'default',
                                                       'created': time.time()}, **request))
                    return self.reply(200, {'shares': DEVICE['shares'], 'results': DEVICE['results'],
                                            'files': DEVICE['files'], 'waiting': len(DEVICE['waiting'])})
            if path.startswith('/api/plugins/hermes-hq-push/device-access/'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                parts = path[len('/api/plugins/hermes-hq-push/device-access/'):].split('/')
                body = self.body_json()
                with LOCK:
                    if len(parts) == 2 and parts[1] == 'pending':
                        handed = [r for r in DEVICE['waiting'] if r['id'] not in DEVICE['results']]
                        return self.reply(200, {'requests': handed})
                    if len(parts) == 3 and parts[1] == 'results':
                        DEVICE['results'][parts[2]] = body
                        DEVICE['waiting'] = [r for r in DEVICE['waiting'] if r['id'] != parts[2]]
                        return self.reply(200, {'ok': True})
                    if len(parts) == 3 and parts[1] == 'files':
                        DEVICE['files'][parts[2]] = {'type': body.get('type'), 'name': body.get('name'),
                                                     'bytes': len(base64.b64decode(body.get('data', '')))}
                        return self.reply(200, {'ok': True})
                return self.reply(404, {'detail': 'Not Found'})
            if path == '/__fixture/prs':
                with LOCK:
                    body = self.body_json()
                    PRS['off'] = bool(body.pop('off', PRS['off']))
                    PRS['answers'].update(body)
                    return self.reply(200, {'asked': PRS['asked']})
            if path == '/api/plugins/hermes-hq-push/sessions/pr-status':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    PRS['asked'] += 1
                    if PRS['off']:
                        return self.reply(501, {'detail': "This Hermes can't report session pull requests"})
                    rows = self.body_json().get('sessions', [])
                    out = [dict({'profile': r['profile'], 'id': r['id'], 'state': 'none'},
                                **PRS['answers'].get(r['profile'] + '/' + r['id'], {})) for r in rows]
                    return self.reply(200, {'sessions': out})
            if path == '/__fixture/voice_config':
                with LOCK:
                    VOICE_CONFIG.update(self.body_json())
                return self.reply(200, copy.deepcopy(VOICE_CONFIG))
            if path == '/__fixture/live_stt':
                with LOCK:
                    LIVE_STT.update(self.body_json())
                    return self.reply(200, copy.deepcopy(LIVE_STT))
            if path == '/__fixture/voice_live':
                with LOCK:
                    VOICE_LIVE.update(self.body_json())
                    return self.reply(200, copy.deepcopy(VOICE_LIVE))
            if path == '/__fixture/voice_live_answer':
                VOICE_LIVE_ANSWER['sdp'] = self.body_json().get('sdp')
                VOICE_LIVE_ANSWER['ready'].set()
                return self.reply(200, {'ok': True})
            if path == '/api/audio/voice-live/session':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                body = self.body_json()
                with LOCK:
                    minted = VOICE_LIVE['session']
                    VOICE_LIVE['sessions'] += 1
                if minted != 'ok':
                    return self.reply(503, {'detail': 'OPENAI_API_KEY is not set on the gateway.'})
                if not body.get('sdp'):
                    return self.reply(400, {'detail': 'empty SDP'})
                VOICE_LIVE_ANSWER['ready'].clear()
                VOICE_LIVE_ANSWER['sdp'] = None
                with LOCK:
                    VOICE_LIVE['offer'] = body['sdp']
                    VOICE_LIVE['history'] = body.get('history')
                if not VOICE_LIVE_ANSWER['ready'].wait(20) or not VOICE_LIVE_ANSWER['sdp']:
                    return self.reply(502, {'detail': 'OpenAI did not answer.'})
                return self.reply(200, {'ok': True, 'session': {'id': 'live_1'},
                                        'transport': {'type': 'webrtc', 'sdp': VOICE_LIVE_ANSWER['sdp']}})
            if path == '/__fixture/grok':
                with LOCK:
                    GROK.update(self.body_json())
                    return self.reply(200, copy.deepcopy(GROK))
            if path == '/api/plugins/hermes-hq-push/voice/grok-live/session':
                # Its body read first, so the next request on this connection reads clean.
                self.body_json()
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    minted = GROK['session']
                if minted != 'ok':
                    return self.reply(503, {'detail': 'no_credentials'})
                host = self.headers.get('Host') or '127.0.0.1'
                return self.reply(200, {'ok': True, 'client_secret': 'xai-secret-1', 'expires_at': 0, 'auth': 'api_key',
                                        'url': f'ws://{host}/__fake_xai/realtime', 'model': 'grok-voice', 'voice': 'Eve',
                                        'instructions': 'Be brief.'})
            if path == '/__fixture/voice':
                with LOCK:
                    VOICE.update(self.body_json())
                return self.reply(200, dict(VOICE))
            if path in ('/api/audio/tts-lease', '/api/audio/stt-lease'):
                if not self.session():
                    return self.reply(401, {'detail': 'Unauthorized'})
                body = self.body_json()
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                with LOCK:
                    STATE['leases'].append({'kind': path.rsplit('/', 1)[1][:3], 'profile': profile,
                                            'active': body.get('active'), 'lease': body.get('lease')})
                return self.reply(200, {'ok': True})
            if path == '/__fixture/stt':
                with LOCK:
                    STT.update(self.body_json())
                    return self.reply(200, copy.deepcopy(STT))
            if path == '/api/audio/transcribe':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                body = self.body_json()
                with LOCK:
                    data = body.get('data_url') or ''
                    STT['calls'].append({'keys': sorted(body), 'mime_type': body.get('mime_type'),
                                         'prefix': data[:data.find(',') + 1] if ',' in data else data[:40],
                                         'bytes': len(base64.b64decode(data.split(',', 1)[1])) if ',' in data else 0,
                                         'profile': parse_qs(urlsplit(self.path).query).get('profile', [''])[0]})
                    if STT['status']:
                        return self.reply(int(STT['status']), {'detail': 'Transcription failed'})
                    return self.reply(200, {'ok': True, 'transcript': STT['transcript'], 'provider': 'fixture'})
            if path == '/__fixture/screen':
                return self.reply(200, display_fixture(self.body_json()))
            if path == '/__fixture/sync':
                # The default bot's ui_meta, as another device's sync writes it: {"meta": {key: value or null}}.
                with LOCK:
                    for key, value in (self.body_json().get('meta') or {}).items():
                        if value is None:
                            DEFAULT_META.pop(key, None)
                        else:
                            DEFAULT_META[key] = value
                    return self.reply(200, {'meta': copy.deepcopy(DEFAULT_META), 'configures': len(STATE['configures'])})
            if path == '/__fixture/tasks':
                with LOCK:
                    return self.reply(200, push_fixture(self.body_json()))
            if path.startswith('/api/plugins/hermes-hq-push/tasks') or path.startswith('/api/plugins/hermes-hq-push/goals'):
                return self.push_tasks('POST', path)
            if path.startswith('/api/tools/toolsets/') and path.endswith('/post-setup'):
                if not self.session():
                    self.body_json()
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                profile = query.get('profile', 'default')
                body = self.body_json()
                status, answer = toolset_rest('POST', path, profile, query, body)
                return self.reply(status, answer)
            if path == '/api/env/reveal':
                return self.providers('POST', path, self.body_json())
            if path.startswith('/api/providers/oauth/') or path.startswith('/api/providers/custom-endpoints'):
                return self.providers('POST', path, self.body_json())
            if path == '/__fixture/oauth':
                with LOCK:
                    ident = self.body_json().get('approve')
                    for signin in SIGNINS.values():
                        if signin['provider'] == ident:
                            signin['status'] = 'approved'
                    for row in OAUTH:
                        if row['id'] == ident:
                            row['logged_in'] = True
                    return self.reply(200, {'ok': True})
            if path == '/__fixture/model':
                body = self.body_json()
                with LOCK:
                    MODEL_FIXTURE.update(body)
                    if body.get('reset'):
                        MODEL_FIXTURE.update({'options': {}, 'fail': {}, 'confirm': False, 'set_fail': {}})
                    return self.reply(200, {'ok': True})
            if path == '/api/model/set':
                if not self.session():
                    self.body_json()
                    return self.reply(401, {'detail': 'unauthorized'})
                body = self.body_json()
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                with LOCK:
                    if profile not in profile_names():
                        return self.reply(404, {'detail': f"Profile '{profile}' not found"})
                    STATE['model_writes'].append({'profile': profile, 'body': body})
                    failure = MODEL_FIXTURE['set_fail'].get(profile) or MODEL_FIXTURE['set_fail'].get('*')
                    if failure:
                        return self.reply(500, {'detail': failure})
                    if body.get('scope') != 'main' or not body.get('provider') or not body.get('model'):
                        return self.reply(422, {'detail': 'scope, provider and model are required'})
                    if MODEL_FIXTURE['confirm'] and not body.get('confirm_expensive_model'):
                        return self.reply(200, {'confirm_required': True, 'confirm_message': MODEL_FIXTURE['confirm_message'],
                                                'target_model': body['model'], 'target_provider': body['provider']})
                    PROFILE_MODELS[profile] = {'model': body['model'], 'provider': body['provider']}
                    return self.reply(200, {'ok': True, 'model': body['model'], 'provider': body['provider']})
            if path == '/__fixture/messaging':
                body = self.body_json()
                with LOCK:
                    if 'platforms' in body:
                        MESSAGING['default'] = body['platforms']
                    if 'pairing' in body:
                        PAIRING.update(body['pairing'])
                return self.reply(200, {})
            if path == '/__fixture/foreign':
                body = self.body_json()
                with LOCK:
                    FOREIGN.update(body)
                return self.reply(200, {})
            if path == '/__fixture/graph':
                body = self.body_json()
                with LOCK:
                    GRAPH.update(body)
                return self.reply(200, {})
            if path.startswith('/api/messaging/platforms/') and path.endswith('/test'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                ident = unquote(path[len('/api/messaging/platforms/'):-len('/test')])
                self.body_json()  # read, so the next request on this connection starts clean
                with LOCK:
                    STATE['messaging_tests'].append(ident)
                if ident == 'slack':
                    return self.reply(200, {'ok': True, 'message': 'Connected as @hermes'})
                return self.reply(200, {'ok': False, 'message': 'Bot token rejected: sk-secretvalue1234567890'})
            if path in ('/api/pairing/approve', '/api/pairing/revoke'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                body = self.body_json()
                with LOCK:
                    STATE['pairing_writes'].append(dict(body, path=path))
                    if path.endswith('approve'):
                        for person in list(PAIRING['pending']):
                            if person['request_id'] == body.get('request_id') and person['platform'] == body.get('platform'):
                                PAIRING['pending'].remove(person)
                                PAIRING['approved'].append({k: person[k] for k in ('platform', 'user_id', 'user_name')})
                                return self.reply(200, {'ok': True})
                        return self.reply(404, {'detail': 'No such request'})
                    PAIRING['approved'] = [p for p in PAIRING['approved']
                                           if not (p['user_id'] == body.get('user_id') and p['platform'] == body.get('platform'))]
                    return self.reply(200, {'ok': True})
            if path == '/__fixture/webhooks':
                body = self.body_json()
                with LOCK:
                    WEBHOOKS.update(body)
                return self.reply(200, {'enabled': WEBHOOKS['enabled']})
            if path in ('/api/webhooks', '/api/webhooks/enable'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                body = self.body_json()
                with LOCK:
                    STATE['webhook_writes'].append({'path': path, 'body': body})
                    if path == '/api/webhooks/enable':
                        WEBHOOKS['enabled'] = True
                        return self.reply(200, {'ok': True, 'enabled': True, 'platform': 'webhook', 'needs_restart': True})
                    if set(body) - {'name', 'description', 'events', 'skills', 'deliver', 'deliver_chat_id', 'deliver_only', 'prompt'}:
                        return self.reply(422, {'detail': 'unknown field'})
                    if any(sub['name'] == body.get('name') for sub in WEBHOOKS['subscriptions']):
                        return self.reply(409, {'detail': 'exists'})
                    sub = {'name': body['name'], 'description': body.get('description', ''), 'events': body.get('events', []),
                           'deliver': body.get('deliver', 'log'), 'enabled': True}
                    WEBHOOKS['subscriptions'].append(sub)
                    return self.reply(200, dict(sub, url='http://127.0.0.1:8644/webhooks/' + sub['name'], secret='whsec_fixture_secret'))
            if path in ('/api/ops/doctor', '/api/ops/security-audit', '/api/ops/backup', '/api/gateway/restart', '/api/hermes/update'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                raw = self.rfile.read(int(self.headers.get('Content-Length') or 0))
                wants_body = path in ('/api/ops/doctor', '/api/ops/backup')
                if wants_body and json.loads(raw or b'null') != {}:
                    return self.reply(422, {'detail': 'this action takes an empty JSON body'})
                with LOCK:
                    if path == '/api/ops/doctor':
                        STATE['doctors'] += 1
                        lines = [(0, '=== hermes doctor ==='), (0, '✓ config readable'), (0.2, '✓ provider anthropic'),
                                 (0.5, '✗ provider openai: no API key')]
                        begin_action('doctor', 0.6, lines, exit_code=1)
                        return self.reply(200, {'ok': True, 'name': 'doctor', 'pid': 4242})
                    if path == '/api/ops/security-audit':
                        begin_action('security-audit', 0.3, [(0, 'No risky settings found.')])
                        return self.reply(200, {'ok': True, 'name': 'security-audit'})
                    if path == '/api/ops/backup':
                        begin_action('backup', 0.3, [(0, 'Wrote ~/.hermes/backups/hermes-backup.zip')])
                        return self.reply(200, {'ok': True, 'name': 'backup'})
                    if path == '/api/gateway/restart':
                        begin_action('gateway-restart', 0.8, [(0, 'Stopping gateway…'), (0.4, 'Starting gateway…'),
                                                              (0.8, '✓ Gateway restarted')])
                        threading.Timer(0.3, drop_sockets).start()
                        return self.reply(200, {'ok': True, 'name': 'gateway-restart'})
                    if not UPDATE['can_apply']:
                        return self.reply(200, {'ok': False, 'error': 'docker_update_unsupported', 'message': 'Hermes runs in Docker here.',
                                                'update_command': 'docker pull nousresearch/hermes-agent:latest'})
                    def updated():
                        UPDATED[0] = True
                    done = '✓ Update complete! (v0.22.3 → v0.23.0)' if UPDATE['bump'] else '✓ Hermes updated'
                    wait = float(UPDATE.get('wait_bots') or 0)
                    tail = [(0.4, '⏸ Paused gateway'), (0.5, '→ Installing dependencies…'),
                            (0.8, 'Restarting gateway'), (1.2, done)]
                    begin_action('hermes-update', 1.2 + wait,
                                 [(0, '⚕ Updating Hermes Agent…'),
                                  (0.1, '⏳ Waiting up to 1905s for in-flight turns on ai.hermes.gateway, ai.hermes.gateway-research to finish before the update...')]
                                 + [(at + wait, text) for at, text in tail], then=updated,
                                 extra={'wait_bots': wait, 'cancel_at': None, 'action_id': 'update-1'})
                    return self.reply(200, {'ok': True, 'name': 'hermes-update'})
            if path == '/api/hermes/update/cancel':
                if not self.session():
                    self.body_json()
                    return self.reply(401, {'detail': 'unauthorized'})
                self.body_json()
                with LOCK:
                    STATE['update_cancels'].append(True)
                    if UPDATE.get('cancel_fail'):
                        return self.reply(409, {'detail': UPDATE['cancel_fail']})
                    action = ACTIONS.get('hermes-update')
                    now = time.time()
                    if not action or action.get('cancel_at') is not None:
                        return self.reply(200, {'cancelled': False, 'pending_exit': False})
                    elapsed = now - action['started']
                    wait = float(action.get('wait_bots') or 0)
                    if wait <= 0 or not (0.1 <= elapsed < 0.4 + wait):
                        return self.reply(200, {'cancelled': False, 'pending_exit': False})
                    action['cancel_at'] = now
                    return self.reply(200, {'cancelled': True, 'pending_exit': False})
            if path == '/api/hermes/update/channel':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                body = self.body_json()
                with LOCK:
                    STATE['update_channels'].append(body)
                    if not UPDATE['selectable']:
                        return self.reply(409, {'detail': 'This install can’t switch update channels.'})
                    if body.get('channel') not in ('stable', 'canary', 'main'):
                        return self.reply(422, {'detail': 'Unknown channel'})
                    UPDATE['channel'] = body['channel']
                    return self.reply(200, update_check())
            if path == '/__fixture/config-issues':
                with LOCK:
                    CONFIG_ISSUES.clear()
                    CONFIG_ISSUES.update(self.body_json())
                    return self.reply(200, {'ok': True})
            if path == '/__fixture/routing':
                with LOCK:
                    body = self.body_json()
                    if 'plugin' in body:
                        DELEGATION_PLUGIN['loaded'] = bool(body['plugin'])
                    for profile, backend in (body.get('backends') or {}).items():
                        delegation_of(profile)['backend'] = backend
                    return self.reply(200, {'ok': True, 'state': ROUTING})
            if path == '/__fixture/auth-health':
                with LOCK:
                    for ident, state in self.body_json().items():
                        AUTH_HEALTH.setdefault(ident, {'status': 'healthy', 'renews': True}).update(state)
                    return self.reply(200, AUTH_HEALTH)
            if path == '/__fixture/update':
                with LOCK:
                    UPDATE.update(self.body_json())
                    return self.reply(200, dict(UPDATE))
            if path.startswith('/api/cron/'):
                return self.cron('POST', path, self.body_json())
            if path.startswith('/api/plugins/kanban/') and path.endswith('/attachments'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                fields = self.multipart()
                status, answer = kanban_rest('POST', path, query, None, fields)
                return self.reply(status, answer)
            if path.startswith('/api/plugins/kanban/'):
                return self.kanban('POST', path, self.body_json())
            if path == '/__fixture/gbrain':
                with LOCK:
                    GBRAIN.update(self.body_json())
                    return self.reply(200, {'facts': len(GBRAIN['facts'])})
            if path.startswith('/api/plugins/hermes-hq-gbrain/'):
                return self.gbrain('POST', path, self.body_json())
            if path == '/__fixture/kanban':
                with LOCK:
                    body = self.body_json()
                    for aid, data in (body.pop('files', None) or {}).items():
                        KANBAN_FILES[str(aid)] = base64.b64decode(data)
                    KANBAN.update(body)
                    return self.reply(200, {'boards': sorted(KANBAN['boards'])})
            if path == '/__fixture/jobs':
                body = self.body_json()
                with LOCK:
                    for job in body.pop('jobs', []):
                        runs = job.pop('runs', [])
                        job = dict(job, _runs=runs)
                        JOBS[job.get('profile', 'default') + '|' + job['id']] = job
                    CRON.update(body)
                    return self.reply(200, {'jobs': sorted(JOBS), **CRON})
            if NOUS['on'] and path == '/__fixture/nous':
                with LOCK:
                    NOUS.update(self.body_json())
                return self.reply(200, {'ok': True})
            if NOUS['on'] and path == '/auth/native/token':
                payload = self.body_json()
                with LOCK:
                    entry = NOUS['codes'].pop(payload.get('code'), None)   # consumed on every path
                    verifier = payload.get('code_verifier') or ''
                    challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).rstrip(b'=').decode()
                    if not entry or entry['challenge'] != challenge or entry['until'] < time.time():
                        return self.reply(400, {'detail': 'Invalid or expired authorization code.'})
                    NOUS['exchanges'] += 1
                    return self.reply(200, self.mint())
            if NOUS['on'] and path == '/auth/native/refresh':
                payload = self.body_json()
                token = payload.get('refresh_token') or ''
                with LOCK:
                    if token in NOUS['spent']:
                        # Reuse detection, as Portal does: a spent refresh token ends the whole session.
                        NOUS['access'].clear(); NOUS['refresh'].clear()
                        NOUS['revoked'] += 1
                        return self.reply(401, {'error': 'session_expired', 'detail': 'Refresh token expired or invalid; start a new sign-in.'})
                    if NOUS['refresh'].pop(token, 0) < time.time():
                        return self.reply(401, {'error': 'session_expired', 'detail': 'Refresh token expired or invalid; start a new sign-in.'})
                    NOUS['spent'].add(token)
                    NOUS['refreshes'] += 1
                    return self.reply(200, self.mint())
            if path == '/__fixture/process':
                body = self.body_json()
                with LOCK:
                    PROCESSES[:] = list(body.get('processes', []))
                return self.reply(200, {'processes': list(PROCESSES)})
            if path == '/__fixture/emit':
                body = self.body_json()
                broadcast({'jsonrpc': '2.0', 'method': 'event',
                           'params': {'type': body.get('type', ''), 'session_id': body.get('session_id', ''),
                                      'payload': body.get('payload', {})}})
                return self.reply(200, {'ok': True})
            if path == '/__fixture/presence':
                body = self.body_json()
                changed = False
                with LOCK:
                    if 'plugin' in body:
                        PRESENCE['plugin'] = body['plugin'] not in (False, None, 'missing', 'off')
                    if 'browsers' in body:
                        PRESENCE['browsers'] = list(body['browsers'] or [])
                        changed = True
                    answer = {'plugin': PRESENCE['plugin'], 'browsers': copy.deepcopy(PRESENCE['browsers']),
                              'activity_sockets': len(PLUGIN_SOCKETS),
                              'health_reads': STATE['presence_health_reads']}
                if changed:
                    broadcast_presence()
                return self.reply(200, answer)
            if path == '/__fixture/browser-watch':
                body = self.body_json()
                frame = None
                state_changed = False
                with LOCK:
                    if body.pop('reset', False):
                        WATCH_STATE['tabs'] = [{'id': 'tab-1', 'title': 'Example Sign In', 'url': 'https://www.example.test/sign-in'},
                                               {'id': 'tab-2', 'title': 'Docs', 'url': 'https://example.test/docs'}]
                        WATCH_STATE['tab'] = 'tab-1'
                        WATCH_STATE['follow'] = True
                        WATCH_STATE['control'] = {'state': 'bot', 'mine': False, 'epoch': 1}
                        WATCH_STATE['ask'] = None
                        WATCH_STATE['view'] = None
                        WATCH_STATE['frame_seq'] = 0
                        STATE['watch_calls'].clear()
                        STATE['watch_acks'].clear()
                    if 'tabs' in body:
                        WATCH_STATE['tabs'] = list(body['tabs'] or [])
                        state_changed = True
                    if 'tab' in body:
                        WATCH_STATE['tab'] = body['tab']
                        state_changed = True
                    if 'follow' in body:
                        WATCH_STATE['follow'] = bool(body['follow'])
                        state_changed = True
                    if 'control' in body:
                        WATCH_STATE['control'] = dict(body['control'] or {})
                        state_changed = True
                    if 'ask' in body:
                        WATCH_STATE['ask'] = body['ask']
                        state_changed = True
                    if body.get('frame'):
                        step = body['frame'] if isinstance(body['frame'], int) and not isinstance(body['frame'], bool) else 1
                        WATCH_STATE['frame_seq'] += max(1, step)
                        frame = watch_frame_message(WATCH_STATE['frame_seq'], WATCH_STATE['tab'],
                                                    WATCH_STATE['control']['epoch'])
                    answer = {'sockets': len(WATCH_SOCKETS), 'calls': copy.deepcopy(STATE['watch_calls']),
                              'acks': list(STATE['watch_acks']), 'state': copy.deepcopy(WATCH_STATE)}
                if frame is not None:
                    with LOCK:
                        live = list(WATCH_SOCKETS)
                    for sock in live:
                        try:
                            sock.send(frame)
                        except OSError:
                            pass
                if state_changed:
                    broadcast_watch_state()
                return self.reply(200, answer)
            if path == '/__fixture/compress':
                with LOCK:
                    COMPRESS.update(self.body_json())
                    return self.reply(200, dict(COMPRESS))
            if path == '/__fixture/prices':
                body = self.body_json()
                with LOCK:
                    PRICES_MODE.update(body)
                    return self.reply(200, dict(PRICES_MODE))
            if path == '/__fixture/usage':
                body = self.body_json()
                with LOCK:
                    USAGE.update(body)
                    return self.reply(200, dict(USAGE))
            if path == '/__fixture/display':
                body = self.rfile.read(int(self.headers.get('Content-Length') or 0))
                with LOCK:
                    DISPLAY.update(json.loads(body or b'{}'))
                return self.reply(200, dict(DISPLAY))
            if path in ('/__fixture/settle', '/__fixture/cancel'):
                self.rfile.read(int(self.headers.get('Content-Length') or 0))
                with LOCK:
                    oldest = next(iter(ASKS.values()), None)
                if oldest is None:
                    return self.reply(404, {'detail': 'nothing is waiting'})
                if path == '/__fixture/settle':
                    settle_ask(oldest, {'answers': {}, 'outcome': 'elsewhere'}, 'elsewhere')
                elif settle_ask(oldest, None, 'cancelled'):
                    emit('request.cancel', {'id': oldest.srq, 'method': oldest.method, 'reason': 'interrupted'})
                return self.reply(200, {'id': oldest.srq})
            if path == '/__fixture/speak':
                with LOCK:
                    SPEAK.update(self.body_json())
                return self.reply(200, dict(SPEAK))
            if path == '/api/audio/speak':
                if not self.session():
                    return self.reply(401, {'detail': 'Unauthorized'})
                payload = self.body_json()
                with LOCK:
                    STATE['spoken'].append(payload.get('text'))
                    fail = SPEAK.get('fail')
                if fail:
                    return self.reply(200, {'ok': False, 'detail': fail})
                clip = ('clip:' + (payload.get('text') or '') + '\n').encode()
                return self.reply(200, {'ok': True, 'mime_type': 'audio/wav',
                                        'data_url': 'data:audio/wav;base64,' + base64.b64encode(clip).decode()})
            if path == '/__fixture/inbox':
                body = self.body_json()
                with LOCK:
                    if 'finish' in body:
                        fin = body['finish']
                        if fin in INBOX['running']:
                            INBOX['running'].remove(fin)
                        for item in INBOX['items']:
                            if item.get('session_id') == fin:
                                item['running'] = False
                    for key in ('items', 'unsupported', 'list_fail', 'read_fail', 'read_fail_ids', 'list_delay',
                                'read_delay', 'unread_count'):
                        if key in body:
                            INBOX[key] = body[key]
                    if 'running' in body:
                        INBOX['running'] = list(body['running'])
                    answer = dict(INBOX)
                if 'finish' in body:
                    fin = body['finish']
                    emit('session.info', {'running': False}, chat=fin if fin in CHATS else None)
                return self.reply(200, answer)
            if path == '/__fixture/chats':
                with LOCK:
                    for stored, spec in self.body_json().items():
                        seed_chat(stored, spec)
                    return self.reply(200, {'chats': sorted(CHATS)})
            if path == '/__fixture/thread':
                with LOCK:
                    THREAD.update(self.body_json())
                    return self.reply(200, dict(THREAD))
            if path == '/__fixture/soul-edit':
                body = self.body_json()
                with LOCK:
                    soul = SOULS.setdefault(body.get('profile') or 'default', {'content': '', 'rev': 0})
                    soul['content'] = body.get('content', '')
                    soul['rev'] += 1
                    return self.reply(200, {'ok': True})
            if path == '/__fixture/profiles':
                with LOCK:
                    PROFILE_FAIL.update(self.body_json())
                    return self.reply(200, dict(PROFILE_FAIL))
            if path == '/__fixture/bots':
                with LOCK:
                    body = self.body_json()
                    DELETED_PROFILES.difference_update(body)
                    BOTS.update(body)
                    return self.reply(200, {'bots': sorted(BOTS)})
            if path == '/__fixture/groups':
                body = self.body_json()
                with LOCK:
                    for seed in body.pop('rooms', []):
                        room = make_room(seed['room_id'], seed.get('owner', 'default'), seed['name'],
                                         [room_member(m) for m in seed['members']])
                        for who, text in seed.get('messages', []):
                            if who == 'you':
                                room_event(room, 'message.user', {'text': text}, {'id': 'user'})
                            else:
                                room_event(room, 'message.member', {'text': text, 'member_id': who},
                                           {'id': who, 'profile': who})
                    GROUPS.update(body)
                    return self.reply(200, dict(GROUPS, rooms=sorted(ROOMS)))
            if path == '/__fixture/delegation':
                body = self.body_json()
                with LOCK:
                    DELEGATION.clear()
                    DELEGATION.update(body)
                return self.reply(200, {'profiles': sorted(DELEGATION)})
            if path == '/__fixture/capabilities':
                body = self.body_json()
                with LOCK:
                    CAPS_REFUSE.clear()
                    CAPS_REFUSE.update(body.pop('refuse', {}))
                    for profile, kinds in body.items():
                        mine = caps_of(profile)
                        for kind, rows in kinds.items():
                            mine[kind] = list(rows)
                    return self.reply(200, {'profiles': sorted(CAPS)})
            if path == '/__fixture/tool-usage':
                body = self.body_json()
                with LOCK:
                    if body.pop('reset', False):
                        CAPS_USAGE.update({'tools': [], 'fail': False})
                    CAPS_USAGE.update(body)
                    return self.reply(200, dict(CAPS_USAGE))
            if path == '/__fixture/toolset-config':
                body = self.body_json()
                with LOCK:
                    if body.pop('reset', False):
                        TOOLSET_CONFIG.clear()
                        TOOLSET_MODELS.clear()
                        TOOLSET_MODEL_CURRENT.clear()
                        TOOLSET_FIXTURE.update({'config_fail': False, 'models_fail': False, 'terminal_fail': False,
                                                'setup_exit': 0, 'setup_lines': []})
                        TERMINAL_FIXTURE.update({'active': 'local', 'backends': []})
                    if 'configs' in body:
                        TOOLSET_CONFIG.clear()
                        TOOLSET_CONFIG.update(copy.deepcopy(body.pop('configs')))
                    if 'models' in body:
                        TOOLSET_MODELS.clear()
                        TOOLSET_MODELS.update(copy.deepcopy(body.pop('models')))
                    if 'terminal' in body:
                        TERMINAL_FIXTURE.clear()
                        TERMINAL_FIXTURE.update(copy.deepcopy(body.pop('terminal')))
                    TOOLSET_FIXTURE.update(body)
                    return self.reply(200, {'configs': sorted(TOOLSET_CONFIG), 'fixture': dict(TOOLSET_FIXTURE)})
            if path == '/__fixture/skill-hub':
                body = self.body_json()
                with LOCK:
                    SKILL_HUB.update(body)
                    return self.reply(200, dict(SKILL_HUB))
            if path == '/__fixture/connector-config':
                body = self.body_json()
                with LOCK:
                    if body.pop('reset', False):
                        CONNECTOR_CONFIG.update({'servers': {}, 'config_fail': False, 'logs_mcp': [], 'logs_agent': [],
                                                 'logs_fail': False, 'logs_no_file': False})
                        REMOVED_SERVER_ROWS.clear()
                    if 'append_mcp' in body:
                        CONNECTOR_CONFIG.setdefault('logs_mcp', []).append(body.pop('append_mcp'))
                    CONNECTOR_CONFIG.update(body)
                    return self.reply(200, {'servers': sorted(CONNECTOR_CONFIG.get('servers') or {})})
            if path == '/__fixture/connector-oauth':
                body = self.body_json()
                with LOCK:
                    if body.pop('reset', False):
                        CONNECTOR_OAUTH.update({'old_redirect': False, 'approve': True, 'error_message': '',
                                                'tools': 4, 'pending_polls': 0, 'start_refuse': '',
                                                'start_code': 4001, 'poll_fail': False})
                        OAUTH_SESSIONS.clear()
                    CONNECTOR_OAUTH.update(body)
                    return self.reply(200, dict(CONNECTOR_OAUTH))
            if path == '/__fixture/connector-add':
                body = self.body_json()
                with LOCK:
                    if body.pop('reset', False):
                        CONNECTOR_ADD.update({'refuse': '', 'code': 4090, 'reload_fail': False, 'add_fail_count': 0, 'add_code': 5000, 'add_message': 'add failed'})
                        REMOVED_SERVER_ROWS.clear()
                    CONNECTOR_ADD.update(body)
                    return self.reply(200, dict(CONNECTOR_ADD))
            if path == '/__fixture/plugin-install':
                body = self.body_json()
                with LOCK:
                    if body.pop('reset', False):
                        PLUGIN_INSTALL.update({'missing_env': [], 'restart_required': True, 'warnings': [],
                                               'name': '', 'key': '', 'refuse': '', 'delay': 0.0})
                    PLUGIN_INSTALL.update(body)
                    return self.reply(200, dict(PLUGIN_INSTALL))
            if path == '/__fixture/env':
                body = self.body_json()
                with LOCK:
                    ENV_FIXTURE.update(body)
                    return self.reply(200, dict(ENV_FIXTURE))
            if path == '/__fixture/env-key':
                body = self.body_json()
                with LOCK:
                    if body.pop('reset', False):
                        ENV_BY_PROFILE.clear()
                    profile = body.get('profile', 'default')
                    key = body.get('key') or 'COMPOSIO_API_KEY'
                    value = body.get('value') or ''
                    if key not in ENV:
                        ENV[key] = {'description': key, 'category': 'custom', 'is_password': True, 'is_set': False}
                    state = env_state(profile)
                    if value:
                        state[key] = {'is_set': True, 'redacted_value': value[:4] + '…' + value[-4:], 'value': value}
                    else:
                        state[key] = {'is_set': False}
                    sync_toolset_configured(profile)
                    return self.reply(200, {'ok': True, 'profile': profile, 'key': key, 'is_set': bool(value)})
            if path == '/__fixture/meta-revision':
                # Another device wrote the key: its revision moves on.
                body = self.body_json()
                with LOCK:
                    revisions = META_REVISIONS.setdefault(body.get('profile', 'default'), {})
                    revisions[body.get('key', 'dispatch-head')] = revisions.get(body.get('key', 'dispatch-head'), 0) + 1
                    return self.reply(200, dict(revisions))
            if path == '/__fixture/profiles-configure':
                body = self.body_json()
                with LOCK:
                    if body.pop('reset', False):
                        PROFILE_CONFIGURE.update({'applied_false': False, 'refuse': '', 'code': 5064})
                    PROFILE_CONFIGURE.update(body)
                    return self.reply(200, dict(PROFILE_CONFIGURE))
            if path == '/api/skills/hub/install':
                if not self.session():
                    self.body_json()
                    return self.reply(401, {'detail': 'unauthorized'})
                body = self.body_json()
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                identifier = body.get('identifier') or ''
                with LOCK:
                    STATE['skill_hub'].append({'profile': profile, 'verb': 'install', 'identifier': identifier})
                    if SKILL_HUB.get('install_refuse'):
                        return self.reply(409, {'detail': SKILL_HUB['install_refuse']})
                    official = caps_of(profile).setdefault('official', [])
                    row = next((r for r in official if r.get('identifier') == identifier), None)
                    if row is None:
                        return self.reply(404, {'detail': 'Skill not found'})
                    name = row.get('name') or identifier.rsplit('/', 1)[-1]
                    outcome = SKILL_HUB.get('install_outcomes', {}).pop(identifier, None) or {}
                    exit_code = outcome.get('exit', 0)
                    if outcome:
                        lines = [(0, text) for text in (outcome.get('lines') or ['Failed to install ' + name])]
                    else:
                        lines = [(0, 'Fetching…'), (0.25, 'Installed ' + name)]
                    action = ('skills-install-' + re.sub(r'[^a-z0-9]+', '-', identifier.lower()).strip('-')
                              + '-1a2b3c4d')
                    def added(profile=profile, identifier=identifier, name=name, row=dict(row), exit_code=exit_code):
                        if exit_code != 0:
                            return
                        mine = caps_of(profile)
                        mine['official'] = [dict(r, installed=True) if r.get('identifier') == identifier else r
                                            for r in mine.get('official', [])]
                        if not any(s.get('name') == name for s in mine['skills']):
                            mine['skills'].append({'name': name, 'description': row.get('description', ''),
                                                   'category': row.get('category', ''), 'enabled': True,
                                                   'usage': 0, 'provenance': 'hub'})
                    begin_action(action, 0.25, lines, exit_code=exit_code, then=added)
                    return self.reply(200, {'ok': True, 'pid': 4242, 'name': action})
            if path == '/api/skills/hub/uninstall':
                if not self.session():
                    self.body_json()
                    return self.reply(401, {'detail': 'unauthorized'})
                body = self.body_json()
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                with LOCK:
                    STATE['skill_hub'].append({'profile': profile, 'verb': 'uninstall', 'name': body.get('name')})
                    if SKILL_HUB.get('uninstall_refuse'):
                        return self.reply(409, {'detail': SKILL_HUB['uninstall_refuse']})
                    name = body.get('name') or ''
                    rows = caps_of(profile)['skills']
                    if not any(row.get('name') == name for row in rows):
                        return self.reply(404, {'detail': 'Skill not found'})
                    action = 'skills-uninstall-' + re.sub(r'[^a-z0-9]+', '-', name.lower()) + '-1a2b3c4d'
                    def removed(profile=profile, name=name):
                        mine = caps_of(profile)['skills']
                        mine[:] = [row for row in mine if row.get('name') != name]
                    begin_action(action, 0.25, [(0, 'Fetching…'), (0.25, 'Uninstalled ' + name)],
                                 exit_code=0, then=removed)
                    return self.reply(200, {'ok': True, 'pid': 4242, 'name': action})
            if path == '/__fixture/projects':
                body = self.body_json()
                with LOCK:
                    PROJECTS_OFF.clear()
                    PROJECTS_OFF.update(body.pop('off', []))
                    for profile, projects in body.items():
                        PROJECTS[profile] = list(projects)
                    return self.reply(200, {'projects': PROJECTS, 'off': sorted(PROJECTS_OFF)})
            if path == '/__fixture/worktrees':
                body = self.body_json()
                with LOCK:
                    if 'unsupported' in body:
                        WORKTREES['unsupported'] = bool(body['unsupported'])
                    if 'sessions' in body:
                        WORKTREES['sessions'] = {str(k): list(v) for k, v in body['sessions'].items()}
                    if 'session_id' in body:
                        WORKTREES['sessions'][str(body['session_id'])] = list(body.get('worktrees', []))
                    return self.reply(200, {'unsupported': WORKTREES['unsupported'], 'sessions': WORKTREES['sessions']})
            if path == '/api/files/mkdir':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                wanted = self.body_json().get('path', '')
                resolved = wanted.replace('~', '/home/hermes', 1)
                with LOCK:
                    STATE['mkdirs'].append(wanted)
                    if resolved.startswith('/home/hermes') and '/' in resolved[1:]:
                        parent, _, name = resolved.rpartition('/')
                        TREE.setdefault(parent, [])
                        if name and name not in TREE[parent]:
                            TREE[parent].append(name)
                        TREE.setdefault(resolved, [])
                return self.reply(200, {'ok': True, 'path': resolved})
            if path == '/__fixture/fence':
                with LOCK:
                    FENCE.update(self.body_json())
                    return self.reply(200, dict(FENCE))
            if path == '/__fixture/files':
                with LOCK:
                    body = self.body_json()
                    for name, data in body.pop('seed', {}).items():
                        FILES[name] = base64.b64decode(data)
                    UPLOAD.update(body)
                    return self.reply(200, dict(UPLOAD, files=sorted(FILES)))
            if path == '/api/files/upload-stream':
                if not self.session():
                    return self.reply(401, {'detail': 'Unauthorized'})
                fields = self.multipart()
                with LOCK:
                    status = UPLOAD['status']
                    target = (fields.get('path') or (None, b''))[1].decode()
                    STATE['uploads'].append({'path': target, 'overwrite': (fields.get('overwrite') or (None, b''))[1].decode(),
                                             'filename': (fields.get('file') or ('', b''))[0]})
                    if status:
                        return self.reply(int(status), {'detail': f'refused with {status}'})
                    if 'file' not in fields or not target.startswith(UPLOAD['root'] + '/'):
                        return self.reply(400, {'detail': 'path must be under the upload root'})
                    if target in FILES and fields['overwrite'][1] != b'true':
                        return self.reply(409, {'detail': 'exists'})
                    FILES[target] = fields['file'][1]
                return self.reply(200, {'ok': True, 'path': target, 'size': len(fields['file'][1])})
            if path == '/__fixture/terminal':
                return self.reply(200, terminal_fixture(self.body_json()))
            if path == '/__fixture/shopping':
                body = self.body_json()
                with LOCK:
                    SHOPPING.update({k: v for k, v in body.items() if k in SHOPPING})
                    return self.reply(200, dict(SHOPPING))
            if path == '/__fixture/redirect':
                body = self.rfile.read(int(self.headers.get('Content-Length') or 0))
                with LOCK:
                    REDIRECT.update(json.loads(body or b'{}'))
                return self.reply(200, dict(REDIRECT))
            if path == '/__fixture/mode':
                body = self.rfile.read(int(self.headers.get('Content-Length') or 0))
                with LOCK:
                    MODE.clear()
                    MODE.update(json.loads(body or b'{}'))
                return self.reply(200, {'mode': dict(MODE)})
            with LOCK:
                mode = dict(MODE)
            if mode and path in ('/auth/password-login', '/api/auth/ws-ticket'):
                self.rfile.read(int(self.headers.get('Content-Length') or 0))
                with LOCK:
                    STATE['refused_dials'] += 1
                data = mode.get('body', '').encode()
                self.send_response(int(mode.get('status', 503)))
                self.send_header('Content-Type', 'text/plain')
                self.send_header('Content-Length', str(len(data)))
                if mode.get('retry_after'):
                    self.send_header('Retry-After', str(mode['retry_after']))
                self.end_headers()
                self.wfile.write(data)
                return
            return super().do_POST()

        def do_GET(self):
            path = self.path.split('?')[0]
            if path.startswith('/api/plugins/hermes-hq-gbrain/'):
                return self.gbrain('GET', path)
            if path == '/api/display/ws' and (self.headers.get('Upgrade') or '').lower() == 'websocket':
                # The ticket is the only credential this route takes.
                display_websocket(self.connection, self.headers['Sec-WebSocket-Key'],
                                  {k: v[-1] for k, v in parse_qs(urlsplit(self.path).query).items()})
                self.close_connection = True
                return
            if path in ('/api/plugins/hermes-hq-screen/health', '/api/plugins/dispatch-screen/health'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                answer = display_health('new' if 'hermes-hq-screen' in path else 'legacy')
                if answer is None:
                    return self.reply(404, {'detail': 'Not Found'})
                if isinstance(answer, tuple):
                    return self.reply(answer[0], answer[1])
                return self.reply(200, answer)
            if path == '/__fixture/screen':
                return self.reply(200, display_answer())
            if path == '/__fake_xai/realtime' and (self.headers.get('Upgrade') or '').lower() == 'websocket':
                grok_websocket(self.connection, self.headers['Sec-WebSocket-Key'], self.headers.get('Sec-WebSocket-Protocol'))
                self.close_connection = True
                return
            if path == '/api/audio/voice-live/status':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    available, mode = VOICE_LIVE['available'], VOICE_LIVE['mode']
                return self.reply(200, {'ok': True, 'mode': mode, 'available': available, 'model': 'gpt-live-1', 'voice': 'marin',
                                        **({} if available else {'reason': 'OPENAI_API_KEY is not set on the gateway.'})})
            if path == '/api/plugins/hermes-hq-push/voice/grok-live/status':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    available = GROK['available']
                return self.reply(200, {'ok': True, 'available': available, 'auth': 'api_key' if available else None,
                                        'model': 'grok-voice', 'voice': 'Eve',
                                        **({} if available else {'reason': 'No xAI login or key on this computer.'})})
            if path == '/api/audio/transcribe-stream' and (self.headers.get('Upgrade') or '').lower() == 'websocket':
                query = {k: v[-1] for k, v in parse_qs(urlsplit(self.path).query).items()}
                if 'ticket' not in query:
                    return self.reply(401, {'detail': 'unauthorized'})
                live_stt_websocket(self.connection, self.headers['Sec-WebSocket-Key'], query)
                self.close_connection = True
                return
            if path == '/api/plugins/hermes-hq-push/terminal' and (self.headers.get('Upgrade') or '').lower() == 'websocket':
                query = {k: v[-1] for k, v in parse_qs(urlsplit(self.path).query).items()}
                if not self.session() and 'ticket' not in query:
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    ready = TERMINAL['addon'] == 'ready' and not TERMINAL['blocked']
                if not ready or 'ticket' not in query:
                    return self.reply(404, {'detail': 'Not Found'})
                terminal_websocket(self.connection, self.headers['Sec-WebSocket-Key'], query)
                self.close_connection = True
                return
            if path == '/api/plugins/hermes-hq-push/status':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    addon = TERMINAL['addon']
                    supported = TERMINAL['supported']
                    off = TERMINAL['off']
                if addon == 'missing':
                    return self.reply(404, {'detail': 'Not Found'})
                if addon == 'outdated':
                    return self.reply(200, {'pluginVersion': '0.9.20'})
                answer = {'pluginVersion': '0.9.25', 'terminal': supported, 'terminalOff': off,
                          'shoppingCards': SHOPPING['cards'], 'shoppingCardsShown': SHOPPING['told'] > 0,
                          'travelCards': True, 'travelCardsShown': SHOPPING['travel_told'] > 0,
                          'draftCards': True, 'draftCardsShown': SHOPPING['draft_told'] > 0,
                          'actCards': True, 'actCardsShown': SHOPPING['ask_told'] > 0,
                          'deviceAccess': True, 'deviceAccessKinds': True}
                with LOCK:
                    if PUSH['installed']:
                        answer.update({'tasks': True, 'task_goals': True})
                return self.reply(200, answer)
            if path == '/__fixture/terminal':
                return self.reply(200, terminal_answer())
            if path == '/__fixture/shopping':
                with LOCK:
                    return self.reply(200, dict(SHOPPING))
            if path.startswith('/api/plugins/hermes-hq-push/tasks') or path.startswith('/api/plugins/hermes-hq-push/goals'):
                return self.push_tasks('GET', path)
            if path == '/__fixture/tasks':
                with LOCK:
                    return self.reply(200, {'writes': copy.deepcopy(PUSH['writes']), 'reads': PUSH['reads'], 'rev': PUSH['rev'],
                                            'tasks': copy.deepcopy(PUSH['tasks']), 'goals': copy.deepcopy(PUSH['goals'])})
            if path in ('/api/plugins/hermes-hq-browser/activity', '/api/plugins/dispatch-browser/activity') \
                    and (self.headers.get('Upgrade') or '').lower() == 'websocket':
                if not self.session() and 'ticket=' not in self.path:
                    return self.reply(401, {'detail': 'unauthorized'})
                plugin_websocket(self.connection, self.headers['Sec-WebSocket-Key'])
                self.close_connection = True
                return
            watch = re.fullmatch(r'/api/plugins/(?:hermes-hq-browser|dispatch-browser)/sessions/([0-9a-f]{24})/watch',
                                 path)
            if watch and (self.headers.get('Upgrade') or '').lower() == 'websocket':
                if not self.session() and 'ticket=' not in self.path:
                    return self.reply(401, {'detail': 'unauthorized'})
                watch_websocket(self.connection, self.headers['Sec-WebSocket-Key'], watch.group(1))
                self.close_connection = True
                return
            if path in ('/api/plugins/hermes-hq-browser/health', '/api/plugins/dispatch-browser/health'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    STATE['presence_health_reads'] += 1
                    ok = bool(PRESENCE['plugin'])
                if not ok:
                    return self.reply(404, {'detail': 'Not Found'})
                return self.reply(200, {'ok': True, 'protocol': 3, 'installed': True,
                                        'features': {'control': True}})
            if path == '/__fixture/presence':
                with LOCK:
                    answer = {'plugin': PRESENCE['plugin'], 'browsers': copy.deepcopy(PRESENCE['browsers']),
                              'activity_sockets': len(PLUGIN_SOCKETS),
                              'health_reads': STATE['presence_health_reads']}
                return self.reply(200, answer)
            if path == '/models.dev.json':
                return self.reply(200, MODELS_DEV)
            if (path.startswith('/api/tools/toolsets/') and (path.endswith('/config') or path.endswith('/models'))) \
                    or path == '/api/tools/terminal/backends':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                profile = query.get('profile', 'default')
                status, answer = toolset_rest('GET', path, profile, query, None)
                return self.reply(status, answer)
            if is_profiles_path(path):
                return self.profiles('GET', path)
            if is_providers_path(path):
                return self.providers('GET', path)
            if is_delegation_path(path):
                return self.delegation('GET', path)
            if path == '/api/config/issues':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                with LOCK:
                    STATE['config_issue_reads'].append(profile)
                    if 'none' in CONFIG_ISSUES:
                        return self.reply(404, {'detail': 'Not Found'})
                    return self.reply(200, {'issues': CONFIG_ISSUES.get(profile, [])})
            if path.startswith('/api/cron/'):
                return self.cron('GET', path)
            if path.startswith('/api/plugins/kanban/attachments/'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                aid = unquote(path[len('/api/plugins/kanban/attachments/'):])
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                with LOCK:
                    STATE['kanban_calls'].append({'verb': 'GET', 'path': 'attachments/' + aid,
                                                  'board': query.get('board', ''), 'body': None, 'fields': None})
                    data = KANBAN_FILES.get(aid)
                if data is None:
                    return self.reply(404, {'detail': 'Attachment not found'})
                self.send_response(200)
                self.send_header('Content-Type', 'application/octet-stream')
                self.send_header('Content-Length', str(len(data)))
                self.end_headers()
                self.wfile.write(data)
                return
            if path.startswith('/api/plugins/kanban/'):
                return self.kanban('GET', path)
            if path == '/api/model/options':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                with LOCK:
                    STATE['model_catalog_reads'].append(profile)
                    failure = MODEL_FIXTURE['fail'].get(profile) or MODEL_FIXTURE['fail'].get('*')
                    providers = MODEL_FIXTURE['options'].get(profile) or DEFAULT_MODEL_OPTIONS
                if failure:
                    return self.reply(500, {'detail': failure})
                return self.reply(200, {'providers': providers})
            if NOUS['on'] and path == '/api/status':
                return self.reply(200, {'version': '1.0.0', 'release_date': '2026.12.01', 'auth_required': True,
                                        'auth_providers': ['basic', 'nous'], 'auth_flows': ['cookie', 'native_pkce']})
            if path == '/api/status':
                return self.reply(200, {'version': 'v0.23.0' if UPDATED[0] and UPDATE['bump'] else 'v0.22.3+fixture', 'release_date': '2026.12.01', 'auth_required': True,
                                        'auth_providers': ['basic'], 'auth_flows': ['cookie'], 'gateway_running': True,
                                        'gateway_state': 'running', 'active_sessions': 2,
                                        'gateway_platforms': {'telegram': {'state': 'connected'},
                                                              'discord': {'state': 'error', 'error_message': 'token rejected'},
                                                              'api_server': 'running'}})
            if path in ('/api/fs/default-cwd', '/api/fs/list', '/api/fs/read-text', '/api/git/review/list', '/api/git/review/diff'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                with LOCK:
                    STATE['workspace'].append(dict(query, route=path))
                where = query.get('path', '').rstrip('/') or '/'
                if path == '/api/fs/default-cwd':
                    return self.reply(200, {'cwd': SITE, 'branch': 'main'})
                if path == '/api/fs/list':
                    if where == SITE + '/secret':
                        return self.reply(200, {'entries': [], 'error': 'EACCES: permission denied'})
                    if where not in TREE:
                        return self.reply(200, {'entries': [], 'error': 'ENOENT: no such file or directory'})
                    entries = [{'name': n, 'path': (where if where != '/' else '') + '/' + n,
                                'isDirectory': ((where if where != '/' else '') + '/' + n) in TREE or n == 'secret'}
                               for n in TREE[where]]
                    return self.reply(200, {'entries': entries})
                if path == '/api/fs/read-text':
                    if where.endswith('big.log'):
                        return self.reply(200, {'path': where, 'text': 'line\n' * 1000, 'truncated': True, 'byteSize': 3 * 1024 * 1024})
                    if where.endswith('.png'):
                        return self.reply(200, {'path': where, 'text': '', 'binary': True})
                    if where not in TEXTS:
                        return self.reply(404, {'detail': 'File not found'})
                    return self.reply(200, {'path': where, 'text': TEXTS[where], 'byteSize': len(TEXTS[where])})
                if where != SITE:
                    return self.reply(400, {'detail': 'fatal: not a git repository (or any of the parent directories): .git'})
                if path == '/api/git/review/list':
                    return self.reply(200, {'files': CHANGES})
                return self.reply(200, {'diff': '--- a/src/app.py\n+++ b/src/app.py\n@@ -1,1 +1,3 @@\n-print("hi")\n+print("hello")\n+print("again")\n+x = 1'})
            if path in ('/api/learning/graph', '/api/learning/node'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                with LOCK:
                    if path == '/api/learning/graph':
                        STATE['graph_reads'].append(query)
                        return self.reply(200, learning_graph(GRAPH['nodes']))
                    STATE['node_reads'].append(query)
                    ident = query.get('id', '')
                    if ident == 'gone' or not ident:
                        return self.reply(404, {'detail': 'not found'})
                    return self.reply(200, {'ok': True, 'kind': 'skill', 'id': ident, 'label': ident,
                                            'content': 'How to do %s, step by step.' % ident})
            if path in ('/api/messaging/platforms', '/api/pairing'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                with LOCK:
                    STATE['messaging_reads'].append({'path': path, 'profile': profile})
                    if path == '/api/pairing':
                        return self.reply(200, json.loads(json.dumps(PAIRING)))
                    if profile not in MESSAGING:
                        return self.reply(404, {'detail': 'Unknown profile'})
                    return self.reply(200, {'platforms': json.loads(json.dumps(MESSAGING[profile]))})
            if path == '/api/webhooks':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    base = 'http://127.0.0.1:8644/webhooks/'
                    subs = [dict(sub, url=base + sub['name'], secret_set=True) for sub in WEBHOOKS['subscriptions']]
                    return self.reply(200, {'enabled': WEBHOOKS['enabled'], 'base_url': base, 'subscriptions': subs})
            if path in ('/api/hermes/update/check', '/api/logs', '/api/analytics/usage') or path.startswith('/api/actions/'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                if path == '/api/hermes/update/check':
                    with LOCK:
                        return self.reply(200, update_check())
                if path == '/api/logs':
                    with LOCK:
                        STATE['log_reads'].append(query)
                    if query.get('file') in ('mcp', 'agent') and (query.get('file') == 'mcp' or 'search' in query):
                        with LOCK:
                            if CONNECTOR_CONFIG.get('logs_fail'):
                                return self.reply(500, {'detail': 'logs failed'})
                            if CONNECTOR_CONFIG.get('logs_no_file'):
                                return self.reply(400, {'detail': 'Unknown log file'})
                            if query.get('file') == 'mcp':
                                lines = list(CONNECTOR_CONFIG.get('logs_mcp') or [])
                            else:
                                needle = (query.get('search') or '').lower()
                                lines = [l for l in (CONNECTOR_CONFIG.get('logs_agent') or []) if needle in l.lower()]
                            return self.reply(200, {'file': query.get('file'), 'lines': [l + '\n' for l in lines]})
                    level = query.get('level')
                    keep = {'ERROR': ('ERROR',), 'WARNING': ('ERROR', 'WARNING')}.get(level)
                    lines = [line + '\n' for line in LOG_LINES if not keep or line.split(' ')[2] in keep]
                    return self.reply(200, {'file': query.get('file'), 'lines': lines})
                if path == '/api/analytics/usage':
                    days = int(query.get('days', '30'))
                    with LOCK:
                        STATE['usage_reads'].append(days)
                        if days == 365 and CAPS_USAGE.get('fail'):
                            return self.reply(500, {'detail': 'usage failed'})
                    return self.reply(200, usage_of(days))
                if path.startswith('/api/actions/') and path.endswith('/status'):
                    name = path[len('/api/actions/'):-len('/status')]
                    if name not in ('gateway-restart', 'hermes-update', 'doctor', 'security-audit', 'backup', 'tools-post-setup') and not name.startswith('skills-'):
                        return self.reply(404, {'detail': f'Unknown action: {name}'})
                    with LOCK:
                        action = ACTIONS.get(name)
                        if not action:
                            return self.reply(200, {'name': name, 'running': False, 'exit_code': None, 'lines': []})
                        now = time.time()
                        elapsed = now - action['started']
                        wait = float(action.get('wait_bots') or 0) if name == 'hermes-update' else 0
                        cancel_at = action.get('cancel_at') if name == 'hermes-update' else None
                        waiting = cancelling = cancelled = can_cancel = False
                        wait_left = None
                        extra = {}
                        if name == 'hermes-update':
                            extra['action_id'] = action.get('action_id', 'update-1')
                        if cancel_at is not None:
                            done = now >= cancel_at + 0.05
                            lines = [text for at, text in action['lines'] if at <= elapsed]
                            if done:
                                lines.append('✗ Update cancelled before install.')
                            cancelling = not done
                            cancelled = done
                            exit_code = 1 if done else None
                            then = None   # a cancelled update never runs its completion hook
                        elif wait > 0:
                            wait_end = 0.4 + wait
                            done = elapsed >= action['seconds']
                            lines = []
                            for at, text in action['lines']:
                                if at >= 0.4:
                                    if elapsed >= at:
                                        lines.append(text)
                                elif elapsed >= at:
                                    lines.append(text)
                            waiting = 0.1 <= elapsed < wait_end and not done
                            can_cancel = waiting
                            wait_left = int(max(0, wait_end - elapsed)) if waiting else None
                            exit_code = action['exit'] if done else None
                            then = action.pop('then', None) if done else None
                        else:
                            done = elapsed >= action['seconds']
                            lines = [text for at, text in action['lines'] if at <= elapsed]
                            exit_code = action['exit'] if done else None
                            then = action.pop('then', None) if done else None
                        if name == 'hermes-update':
                            extra.update({'waiting_for_idle': waiting, 'can_cancel': can_cancel,
                                          'cancelling': cancelling, 'cancelled': cancelled,
                                          'wait_remaining_s': wait_left})
                    if then:
                        then()
                    answer = {'name': name, 'running': not done, 'exit_code': exit_code,
                              'lines': [line + '\n' for line in lines]}
                    answer.update(extra)
                    return self.reply(200, answer)
                return self.reply(404, {'detail': 'not found'})
            if NOUS['on'] and path == '/auth/native/authorize':
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                target = urlsplit(query.get('redirect_uri', ''))
                if (query.get('provider') != 'nous' or query.get('code_challenge_method') != 'S256'
                        or not query.get('code_challenge') or target.scheme != 'http'
                        or target.hostname not in ('127.0.0.1', '::1') or target.username or target.fragment):
                    return self.reply(400, {'detail': 'invalid native sign-in request'})
                with LOCK:
                    if NOUS['deny']:
                        location = f"{query['redirect_uri']}?error=access_denied&state={query.get('state', '')}"
                    else:
                        code = secrets.token_urlsafe(16)
                        NOUS['codes'][code] = {'challenge': query['code_challenge'], 'until': time.time() + 120}
                        location = f"{query['redirect_uri']}?code={code}&state={query.get('state', '')}"
                self.send_response(302)
                self.send_header('Location', location)
                self.send_header('Content-Length', '0')
                self.end_headers()
                return
            if path == '/__fixture/state':
                with LOCK, gateway.lock:
                    state = dict(STATE, passwordPosts=gateway.counts['passwordPosts'], logins=gateway.counts['logins'],
                                 provider=gateway.counts.get('provider'), pending=len(QUEUE))
                    if NOUS['on']:
                        state['nous'] = {k: NOUS[k] for k in ('exchanges', 'refreshes', 'revoked', 'bearer_reads')}
                return self.reply(200, state)
            path = self.path.split('?')[0]
            if path == '/api/profiles/sessions/sidebar':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                limit = int(query.get('recents_limit') or 50)
                with LOCK:
                    STATE['sidebar_reads'] += 1
                    rows = [chat_row(stored) for stored, chat in CHATS.items()
                            if not chat['hidden'] and not chat['archived'] and chat['history']]
                rows.sort(key=lambda r: -(r['last_active'] or 0))
                pinned = [r for r in rows[limit:] if r['pinned']]
                return self.reply(200, {'recents': {'sessions': rows[:limit] + pinned, 'total': len(rows)},
                                        'cron': {'sessions': []}, 'messaging': {'sessions': [], 'total': 0}})
            if path == '/api/profiles/sessions':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                archived = query.get('archived') or 'exclude'
                least = int(query.get('min_messages') or 0)
                with LOCK:
                    rows = [chat_row(stored) for stored, chat in CHATS.items() if not chat['hidden']
                            and (archived == 'include' or (archived == 'only') == chat['archived'])
                            and len(chat['history']) >= least]
                rows.sort(key=lambda r: -(r['last_active'] or 0))
                return self.reply(200, {'sessions': rows[:int(query.get('limit') or 50)], 'total': len(rows)})
            if path == '/api/sessions/search':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                with LOCK:
                    STATE['searches'].append({'q': query.get('q', ''), 'profile': query.get('profile', 'default')})
                    return self.reply(200, {'results': search(query.get('q', ''), query.get('profile', 'default'))})
            if path == '/api/files':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    return self.reply(200, {'path': UPLOAD['root'], 'entries': []})
            if path == '/api/fs/download':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                wanted = parse_qs(urlsplit(self.path).query).get('path', [''])[0]
                with LOCK:
                    STATE['downloads'].append(wanted)
                    data = FILES.get(wanted)
                if data is None:
                    return self.reply(404, {'detail': 'File not found'})
                self.send_response(200)
                self.send_header('Content-Type', 'application/octet-stream')
                self.send_header('Content-Length', str(len(data)))
                self.end_headers()
                self.wfile.write(data)
                return
            if path == '/api/fs/read-data-url':
                # A picture as a data address, for the Artifacts page's tiles.
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                wanted = query.get('path', '')
                with LOCK:
                    STATE['data_urls'].append({'path': wanted, 'session_id': query.get('session_id'),
                                               'profile': query.get('profile')})
                    data = FILES.get(wanted)
                if data is None:
                    return self.reply(404, {'detail': 'File not found'})
                kind = {'png': 'image/png', 'jpg': 'image/jpeg', 'jpeg': 'image/jpeg', 'gif': 'image/gif',
                        'webp': 'image/webp'}.get(wanted.rsplit('.', 1)[-1].lower(), 'application/octet-stream')
                return self.reply(200, {'dataUrl': f'data:{kind};base64,' + base64.b64encode(data).decode()})
            if path == '/api/skills/hub/official':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                with LOCK:
                    return self.reply(200, {'skills': caps_of(profile).get('official', [])})
            if path == '/api/skills/content':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                query = {k: v[0] for k, v in parse_qs(urlsplit(self.path).query).items()}
                profile = query.get('profile', 'default')
                name = query.get('name', '')
                with LOCK:
                    STATE['skill_content_reads'].append({'profile': profile, 'name': name})
                    row = next((r for r in caps_of(profile)['skills'] if r.get('name') == name), None)
                if row is None:
                    return self.reply(404, {'detail': 'Skill not found'})
                content = row.get('content')
                if not content:
                    content = ('---\nname: %s\ndescription: %s\n---\n# %s\n\nHow to do %s, step by step.\n'
                               % (name, row.get('description', ''), name, name))
                return self.reply(200, {'name': name, 'content': content,
                                        'path': f'/home/hermes/.hermes/skills/{name}/SKILL.md'})
            if path in ('/api/skills', '/api/tools/toolsets'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                profile = parse_qs(urlsplit(self.path).query).get('profile', ['default'])[0]
                with LOCK:
                    mine = caps_of(profile)
                    return self.reply(200, mine['skills'] if path == '/api/skills' else mine['toolsets'])
            if path == '/api/config':
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                with LOCK:
                    if CONNECTOR_CONFIG.get('config_fail'):
                        return self.reply(500, {'detail': 'config failed'})
                    return self.reply(200, {'model': 'fixture-model', 'display': dict(DISPLAY), 'stt': dict(VOICE_CONFIG['stt'], enabled=STT['enabled']), 'tts': copy.deepcopy(VOICE_CONFIG['tts']), 'voice': dict(VOICE),
                                            'mcp_servers': copy.deepcopy(CONNECTOR_CONFIG.get('servers') or {})})
            if path.startswith('/api/sessions/') and path.endswith('/mutation-snapshot'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                wanted = unquote(path[len('/api/sessions/'):-len('/mutation-snapshot')])
                with LOCK:
                    if not FENCE['on']:
                        return self.reply(404, {'detail': 'Not Found'})
                    chat = CHATS.get(wanted)
                    return self.reply(200, {'session_id': wanted, 'exists': chat is not None,
                                            'runtime_revision': chat.get('revision', 0) if chat else 0,
                                            'runtime_generation': FENCE['generation']})
            if path.startswith('/api/sessions/') and path.endswith('/messages'):
                if not self.session():
                    return self.reply(401, {'detail': 'unauthorized'})
                wanted = unquote(path[len('/api/sessions/'):-len('/messages')])
                if wanted not in CHATS:
                    return self.reply(404, {'detail': 'Session not found'})
                query = parse_qs(urlsplit(self.path).query)
                order = query.get('order', ['latest'])[0]
                limit = min(int(query.get('limit', ['500'])[0]), 500)
                offset = int(query.get('offset', ['0'])[0])
                with LOCK:
                    kept = CHATS[wanted]['history']
                    if order == 'latest':   # offset counts back from the newest row; still oldest first
                        end = max(0, len(kept) - offset)
                        rows = kept[max(0, end - limit):end]
                    else:
                        rows = kept[offset:offset + limit]
                with LOCK:
                    STATE['history_reads'] += 1
                    if order == 'oldest':   # the Artifacts page reads transcripts this way
                        STATE['oldest_reads'].append({'session': wanted, 'offset': offset, 'limit': limit})
                return self.reply(200, {'session_id': wanted, 'profile': query.get('profile', ['default'])[0],
                                        'messages': rows,
                                        'pagination': {'limit': limit, 'offset': offset, 'order': order, 'returned': len(rows)}})
            return super().do_GET()

    return Handler


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--port', type=int, required=True)
    parser.add_argument('--credentials', required=True, help='where to write the one-off username and password (0600)')
    parser.add_argument('--history', help='a JSON file of stored rows the chat starts with')
    parser.add_argument('--nous', action='store_true', help='offer Sign in with Nous, with the fake as Portal')
    parser.add_argument('--access-ttl', type=int, default=300, help='seconds a Nous access token lasts')
    args = parser.parse_args()
    NOUS['on'], NOUS['ttl'] = args.nous, args.access_ttl
    if args.history:
        with open(args.history) as handle:
            HISTORY.extend(json.load(handle))
    # Started again with the same file, the fake keeps the account it made, so a saved gateway signs in
    # again with no new password.
    existing = None
    if os.path.lexists(args.credentials):
        with open(args.credentials, encoding='utf-8') as handle:
            existing = json.load(handle)
        if not isinstance(existing.get('username'), str) or not isinstance(existing.get('password'), str):
            sys.exit(f'{args.credentials} holds no username and password; remove it to start with a new account')
    username = existing['username'] if existing else 'lookout-' + secrets.token_hex(3)
    password = existing['password'] if existing else secrets.token_urlsafe(12)
    gateway = auth.Gateway(username, password, True, None)
    url = f'http://127.0.0.1:{args.port}'
    with ThreadingHTTPServer(('127.0.0.1', args.port), handler(gateway)) as server:
        if not existing or existing.get('url') != url:
            # Written whole beside it and moved into place, so whoever waits for the file never reads half of it.
            if os.path.islink(args.credentials):
                sys.exit(f'{args.credentials} is a link; give a plain file')
            partial = args.credentials + '.partial'
            fd = os.open(partial, os.O_WRONLY | os.O_NOFOLLOW | os.O_CREAT | os.O_TRUNC, 0o600)
            with os.fdopen(fd, 'w') as handle:
                json.dump({'url': url, 'username': username, 'password': password}, handle)
            os.replace(partial, args.credentials)
        print(f'chat gateway on 127.0.0.1:{args.port}' + (' (the same account as before)' if existing else ''), flush=True)
        server.serve_forever()


if __name__ == '__main__':
    sys.exit(main())
