#!/usr/bin/env python3
# Lookout: HQ for Hermes agents, as a native Omarchy app.
# Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
# A stand-in for Claude Code's stream-json mode, for the tests: it asks to write a note, reads freely, and logs what it heard.
import json, os, sys

args = sys.argv[1:]
log = os.environ.get("LOOKOUT_FAKE_APP_LOG")
session = args[args.index("--session-id") + 1] if "--session-id" in args else args[args.index("--resume") + 1]

def out(obj):
    sys.stdout.write(json.dumps(obj) + "\n")
    sys.stdout.flush()

def read():
    line = sys.stdin.readline()
    return json.loads(line) if line.strip() else None

first = read()
text = first["message"]["content"]
if log:
    with open(log, "a") as f:
        f.write(json.dumps({"app": "claude", "args": args, "cwd": os.getcwd(), "text": text}) + "\n")

def ask(n, tool, inp):
    out({"type": "control_request", "request_id": "req-%d" % n, "request": {"subtype": "can_use_tool", "tool_name": tool, "input": inp}})
    while True:
        m = read()
        if m is None:
            sys.exit(1)
        if m.get("type") == "control_response" and m["response"]["request_id"] == "req-%d" % n:
            return m["response"]["response"]

reply = "Nothing to do."
if "write" in text:
    path = os.path.join(os.getcwd(), "note.txt")
    inp = {"file_path": path, "content": "Hello from Claude Code"}
    out({"type": "assistant", "message": {"content": [{"type": "tool_use", "id": "tu1", "name": "Write", "input": inp}]}})
    answer = ask(1, "Write", inp)
    if answer["behavior"] == "allow":
        with open(path, "w") as f:
            f.write(inp["content"])
        out({"type": "user", "message": {"content": [{"type": "tool_result", "tool_use_id": "tu1", "content": "written"}]}})
        reply = "I wrote note.txt."
    else:
        out({"type": "user", "message": {"content": [{"type": "tool_result", "tool_use_id": "tu1", "is_error": True, "content": answer["message"]}]}})
        reply = "I didn't write it: " + answer["message"]
elif "read" in text:
    path = os.path.join(os.getcwd(), "note.txt")
    answer = ask(2, "Read", {"file_path": path})
    with open(path) as f:
        reply = "It says: " + f.read() if answer["behavior"] == "allow" else "Not allowed."

for i in range(0, len(reply), 6):
    out({"type": "stream_event", "event": {"type": "content_block_delta", "index": 0, "delta": {"type": "text_delta", "text": reply[i:i + 6]}}})
out({"type": "result", "subtype": "success", "is_error": False, "result": reply, "session_id": session})
read()  # Lookout closes stdin when it has the answer
