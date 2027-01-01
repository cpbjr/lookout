#!/usr/bin/env python3
# Lookout: HQ for Hermes agents, as a native Omarchy app.
# Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
# A stand-in for `codex app-server`, for the tests: JSON-RPC over stdio; "run" asks to run a command.
import json, os, sys

log = os.environ.get("LOOKOUT_FAKE_APP_LOG")

def out(obj):
    sys.stdout.write(json.dumps(obj) + "\n")
    sys.stdout.flush()

def note(obj):
    if log:
        with open(log, "a") as f:
            f.write(json.dumps(obj) + "\n")

note({"app": "codex", "args": sys.argv[1:], "cwd": os.getcwd()})
for line in sys.stdin:
    if not line.strip():
        continue
    m = json.loads(line)
    method, params = m.get("method"), m.get("params", {})
    if method == "initialize":
        out({"id": m["id"], "result": {"userAgent": "fake"}})
    elif method == "config/read":
        out({"id": m["id"], "result": {"config": {"mcp_servers": {"mine": {"command": "x"}}}}})
    elif method == "thread/start":
        note({"app": "codex", "thread": params})
        out({"id": m["id"], "result": {"thread": {"id": "th-1"}}})
    elif method == "turn/start":
        text = params["input"][0]["text"]
        note({"app": "codex", "turn": params, "text": text})
        out({"id": m["id"], "result": {"turn": {"id": "tu-1"}}})
        reply = "Nothing to run."
        if "run" in text:
            out({"id": "srv-1", "method": "item/commandExecution/requestApproval",
                 "params": {"threadId": "th-1", "turnId": "tu-1", "itemId": "c1", "command": "echo hi", "reason": "To say hi"}})
            answer = json.loads(sys.stdin.readline())
            if answer["result"]["decision"] == "accept":
                item = {"type": "commandExecution", "id": "c1", "command": "echo hi", "status": "inProgress"}
                out({"method": "item/started", "params": {"item": item}})
                out({"method": "item/completed", "params": {"item": dict(item, status="completed", aggregatedOutput="hi\n", exitCode=0)}})
                reply = "It printed hi."
            else:
                reply = "You declined, so I didn't run it."
        for i in range(0, len(reply), 5):
            out({"method": "item/agentMessage/delta", "params": {"delta": reply[i:i + 5]}})
        out({"method": "turn/completed", "params": {"turn": {"id": "tu-1", "status": "completed"}}})
