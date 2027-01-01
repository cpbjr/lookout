#!/usr/bin/env python3
# Lookout: HQ for Hermes agents, as a native Omarchy app.
# Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
"""A loopback stand-in for a model provider, for Bots on this computer (docs/own-bots.md). Invented data only.

  POST /v1/chat/completions   OpenAI's streamed chat completions (and so Ollama's): "Hi from your own Bot. You said:
                              <last message>." in pieces; a message with "slow reply" streams slowly; a key
                              "wrong-key" is refused (401)
  POST /v1/messages           Anthropic's streamed Messages API, the same words
  GET  /__state               every request seen: path, model, key, messages
  A message with "write a note", "write a hook", "list my files", "run echo", "open a page" (on this computer),
  "open a public page" or "leave the folder", among others, first gets a tool call
  (write_file, list_files, run_command, read_file outside the folder); after the tool's result, "Done. The tool
  said: <result>".
"""
import argparse
import json
import re
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SEEN = []
# What a message asks for, as a tool call the fake makes before it answers.
TOOL_ASKS = [('write a note', 'write_file', {'path': 'note.txt', 'content': 'Hello from the Bot'}),
             ('list my files', 'list_files', {'path': '.'}),
             ('run echo', 'run_command', {'command': 'echo hi'}),
             ('leave the folder', 'read_file', {'path': '../../../etc/passwd'}),
             ('remember that', 'remember', {'text': 'Likes short answers'}),
             ('forget that', 'forget', {'text': 'Likes short answers'}),
             ('use the haiku skill', 'use_skill', {'name': 'haiku'}),
             ('open a page', 'fetch_url', {'url': 'http://127.0.0.1:9/page'}),
             ('open a public page', 'fetch_url', {'url': 'https://lookout.invalid/page'}),
             ('write a hook', 'write_file', {'path': '.git/hooks/pre-commit', 'content': 'echo hooked'}),
             ('add a task', 'tasks_add', {'title': 'Buy milk', 'who': 'me'}),
             ('list the tasks', 'tasks_list', {}),
             ('make a tile', 'save_tile', {'name': 'Weather Now', 'html': '<html><title>Weather</title><body>Sunny</body></html>'}),
             ('read my tile', 'read_tile', {'tile': 'Weather Now'}),
             ('keep this as a skill', 'save_skill', {'name': 'limerick', 'description': 'Answers in a limerick',
                                                     'instructions': 'Write five lines: AABBA.'}),
             ('name it badly', 'save_skill', {'name': 'Bad Name', 'description': 'x', 'instructions': 'y'})]
# Changing a task takes its id from what a tool said earlier in the chat: "mark it ready" the first task seen,
# "finish call mom" the one called Call mom.
TASK_CHANGES = [('mark it ready', None, {'status': 'ready', 'status_note': 'Have a look'}),
                ('finish call mom', 'Call mom', {'status': 'done'})]
LOCK = threading.Lock()


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *_):
        pass

    def reply(self, status, body):
        data = json.dumps(body).encode()
        self.send_response(status)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == '/__state':
            with LOCK:
                return self.reply(200, {'seen': SEEN})
        return self.reply(404, {'error': {'message': 'not here'}})

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get('Content-Length') or 0)) or b'{}')
        anthropic = self.path == '/v1/messages'
        key = self.headers.get('x-api-key') if anthropic else (self.headers.get('Authorization') or '').removeprefix('Bearer ')
        messages = body.get('messages') or []
        with LOCK:
            SEEN.append({'path': self.path, 'model': body.get('model'), 'key': key, 'messages': messages,
                         'system': body.get('system')})
        if self.path not in ('/v1/chat/completions', '/v1/messages'):
            return self.reply(404, {'error': {'message': 'not here'}})
        if key == 'wrong-key':
            return self.reply(401, {'error': {'message': 'Incorrect API key provided.'}})
        last = next((m.get('content') for m in reversed(messages) if m.get('role') == 'user'), '')
        # Tool steps: after a tool's result, say what it was; before one, ask for it.
        final = messages[-1] if messages else {}
        result = None
        if final.get('role') == 'tool':
            result = final.get('content') or ''
        elif final.get('role') == 'user' and isinstance(final.get('content'), list):
            blocks = [b for b in final['content'] if isinstance(b, dict) and b.get('type') == 'tool_result']
            if blocks:
                result = blocks[-1].get('content') or ''
        call = None
        if result is None:
            for words, name, args in TOOL_ASKS:
                if words in (last or ''):
                    call = (name, args)
            said = json.dumps(messages)
            for words, title, args in TASK_CHANGES:
                if words in (last or ''):
                    pattern = (r'\\"id\\":\s*\\"([0-9a-f]{32})\\"' if title is None else
                               r'\\"id\\":\s*\\"([0-9a-f]{32})\\"[^}]*?\\"title\\":\s*\\"' + re.escape(title) + r'\\"')
                    found = re.search(pattern, said)
                    call = ('tasks_update', dict(args, id=found.group(1) if found else 'none'))
        if result is not None:
            text = f'Done. The tool said: {result[:80]}'
        else:
            text = f'Hi from your own Bot. You said: {last}.'
        slow = 'slow reply' in (last or '')
        # Each reply counts 1,000 tokens in (200 of them cached) and 500 out, where the client asks; "uncounted" says none.
        counted = 'uncounted' not in (last or '')
        usage = (b'data: ' + json.dumps({'choices': [], 'usage': {'prompt_tokens': 1000, 'completion_tokens': 500,
                 'prompt_tokens_details': {'cached_tokens': 200}}}).encode() + b'\n\n'
                 if counted and not anthropic and (body.get('stream_options') or {}).get('include_usage') else b'')
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream')
        self.send_header('Connection', 'close')
        self.end_headers()
        try:
            if anthropic:
                self.wfile.write(b'event: message_start\ndata: ' + json.dumps({'type': 'message_start', 'message': {'usage':
                                 {'input_tokens': 800, 'cache_read_input_tokens': 200} if counted else {}}}).encode() + b'\n\n')
                if counted:
                    self.wfile.write(b'data: {"type":"message_delta","usage":{"output_tokens":500}}\n\n')
            if call is not None:
                name, args = call
                raw = json.dumps(args)
                if anthropic:
                    self.wfile.write(b'data: ' + json.dumps({'type': 'content_block_start', 'index': 1, 'content_block':
                                                             {'type': 'tool_use', 'id': 'toolu_1', 'name': name, 'input': {}}}).encode() + b'\n\n')
                    for i in range(0, len(raw), 10):
                        self.wfile.write(b'data: ' + json.dumps({'type': 'content_block_delta', 'index': 1, 'delta':
                                                                 {'type': 'input_json_delta', 'partial_json': raw[i:i + 10]}}).encode() + b'\n\n')
                    self.wfile.write(b'data: {"type":"message_stop"}\n\n')
                else:
                    self.wfile.write(b'data: ' + json.dumps({'choices': [{'index': 0, 'delta': {'tool_calls': [
                        {'index': 0, 'id': 'call_1', 'type': 'function', 'function': {'name': name, 'arguments': ''}}]}}]}).encode() + b'\n\n')
                    for i in range(0, len(raw), 10):
                        self.wfile.write(b'data: ' + json.dumps({'choices': [{'index': 0, 'delta': {'tool_calls': [
                            {'index': 0, 'function': {'arguments': raw[i:i + 10]}}]}}]}).encode() + b'\n\n')
                    self.wfile.write(b'data: {"choices":[{"index":0,"delta":{},"finish_reason":"tool_calls"}]}\n\n' + usage + b'data: [DONE]\n\n')
                self.wfile.flush()
                self.close_connection = True
                return
            for i in range(0, len(text), 8):
                piece = text[i:i + 8]
                event = ({'type': 'content_block_delta', 'index': 0, 'delta': {'type': 'text_delta', 'text': piece}} if anthropic
                         else {'choices': [{'index': 0, 'delta': {'content': piece}}]})
                self.wfile.write(b'data: ' + json.dumps(event).encode() + b'\n\n')
                self.wfile.flush()
                time.sleep(0.25 if slow else 0.01)
            self.wfile.write(b'data: {"type":"message_stop"}\n\n' if anthropic else usage + b'data: [DONE]\n\n')
        except (BrokenPipeError, ConnectionResetError):
            pass
        self.close_connection = True


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--port', type=int, required=True)
    args = parser.parse_args()
    ThreadingHTTPServer(('127.0.0.1', args.port), Handler).serve_forever()


if __name__ == '__main__':
    main()
