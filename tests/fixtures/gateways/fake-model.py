#!/usr/bin/env python3
# Lookout: HQ for Hermes agents, as a native Omarchy app.
# Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
"""A loopback stand-in for a model provider, for Bots on this computer (docs/own-bots.md). Invented data only.

  POST /v1/chat/completions   OpenAI's streamed chat completions (and so Ollama's): "Hi from your own Bot. You said:
                              <last message>." in pieces; a message with "slow reply" streams slowly; a key
                              "wrong-key" is refused (401)
  POST /v1/messages           Anthropic's streamed Messages API, the same words
  GET  /__state               every request seen: path, model, key, messages
"""
import argparse
import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SEEN = []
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
        text = f'Hi from your own Bot. You said: {last}.'
        slow = 'slow reply' in last
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream')
        self.send_header('Connection', 'close')
        self.end_headers()
        try:
            if anthropic:
                self.wfile.write(b'event: message_start\ndata: {"type":"message_start"}\n\n')
            for i in range(0, len(text), 8):
                piece = text[i:i + 8]
                event = ({'type': 'content_block_delta', 'index': 0, 'delta': {'type': 'text_delta', 'text': piece}} if anthropic
                         else {'choices': [{'index': 0, 'delta': {'content': piece}}]})
                self.wfile.write(b'data: ' + json.dumps(event).encode() + b'\n\n')
                self.wfile.flush()
                time.sleep(0.25 if slow else 0.01)
            self.wfile.write(b'data: {"type":"message_stop"}\n\n' if anthropic else b'data: [DONE]\n\n')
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
