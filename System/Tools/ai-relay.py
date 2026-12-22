#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Auroura Lumi AI relay: plain HTTP in front of an AI provider.

Auroura has no TLS yet, so Lumi cannot call an AI service directly. Run this on your PC or a small server
and put its address in Settings > Lumi AI. Your API key stays here, never on the OS.

    AI_PROVIDER=gemini     GEMINI_API_KEY=...    python3 ai-relay.py --port 8090
    AI_PROVIDER=openai     OPENAI_API_KEY=...    python3 ai-relay.py            # OpenAI or any OpenAI-compatible server
    AI_PROVIDER=openai     OPENAI_BASE_URL=http://localhost:11434/v1 OPENAI_MODEL=llama3.2  (Ollama, LM Studio...)
    AI_PROVIDER=anthropic  ANTHROPIC_API_KEY=... python3 ai-relay.py
    AI_PROVIDER=mock       python3 ai-relay.py                                   # no network: echoes, for testing

Optional: GEMINI_MODEL, OPENAI_MODEL, ANTHROPIC_MODEL, RELAY_PER_MINUTE (default 30 requests per client).
Protocol: GET /ask?q=<question>&h=<previous answer>  ->  200 text/plain (ASCII, at most 600 characters).
"""
import argparse, collections, http.server, json, os, time, urllib.error, urllib.parse, urllib.request

SYSTEM = ("You are Lumi, the assistant built into Auroura OS, a small hobby operating system. Answer in plain text only, "
          "no markdown, in at most 80 words. Be accurate; say so when you are not sure.")
MAXOUT = 600
LIMIT = int(os.environ.get('RELAY_PER_MINUTE', '30'))
seen = collections.defaultdict(list)

def post(url, payload, headers):
    req = urllib.request.Request(url, json.dumps(payload).encode(), dict(headers, **{'Content-Type': 'application/json'}))
    with urllib.request.urlopen(req, timeout=40) as r:
        return json.load(r)

def ask_provider(q, h):
    p = os.environ.get('AI_PROVIDER', 'mock').lower()
    if p == 'mock':
        return 'Mock AI answer: ' + q
    user = q if not h else 'Previous answer (context): %s\n\nQuestion: %s' % (h, q)
    if p == 'gemini':
        m = os.environ.get('GEMINI_MODEL', 'gemini-1.5-flash')
        d = post('https://generativelanguage.googleapis.com/v1beta/models/%s:generateContent' % m,
                 {'system_instruction': {'parts': [{'text': SYSTEM}]}, 'contents': [{'role': 'user', 'parts': [{'text': user}]}]},
                 {'x-goog-api-key': os.environ['GEMINI_API_KEY']})
        return d['candidates'][0]['content']['parts'][0]['text']
    if p == 'openai':
        base = os.environ.get('OPENAI_BASE_URL', 'https://api.openai.com/v1').rstrip('/')
        d = post(base + '/chat/completions', {'model': os.environ.get('OPENAI_MODEL', 'gpt-4o-mini'), 'max_tokens': 300,
                 'messages': [{'role': 'system', 'content': SYSTEM}, {'role': 'user', 'content': user}]},
                 {'Authorization': 'Bearer ' + os.environ.get('OPENAI_API_KEY', 'none')})
        return d['choices'][0]['message']['content']
    if p == 'anthropic':
        d = post('https://api.anthropic.com/v1/messages', {'model': os.environ.get('ANTHROPIC_MODEL', 'claude-3-5-haiku-latest'), 'max_tokens': 300,
                 'system': SYSTEM, 'messages': [{'role': 'user', 'content': user}]},
                 {'x-api-key': os.environ['ANTHROPIC_API_KEY'], 'anthropic-version': '2023-06-01'})
        return d['content'][0]['text']
    raise ValueError('unknown AI_PROVIDER %r' % p)

def clean(t):                                              # Auroura's fonts are ASCII: keep it simple
    t = ''.join(c if 32 <= ord(c) < 127 else (' ' if c in '\n\r\t' else '?') for c in t)
    t = ' '.join(t.split())
    return t[:MAXOUT - 3] + '...' if len(t) > MAXOUT else t

class Relay(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'
    def reply(self, code, text):
        b = text.encode(); self.send_response(code); self.send_header('Content-Type', 'text/plain'); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        if u.path != '/ask': return self.reply(404, 'not found')
        now = time.time(); hist = [t for t in seen[self.client_address[0]] if now - t < 60]; seen[self.client_address[0]] = hist
        if len(hist) >= LIMIT: return self.reply(429, 'too many requests')
        hist.append(now)
        qs = urllib.parse.parse_qs(u.query)
        q = (qs.get('q', [''])[0])[:200].strip(); h = (qs.get('h', [''])[0])[:150].strip()
        if not q: return self.reply(400, 'missing q')
        try:
            self.reply(200, clean(ask_provider(q, h)) or '(no answer)')
        except urllib.error.HTTPError as e:
            self.reply(401 if e.code in (401, 403) else 429 if e.code == 429 else 502, 'provider error %d' % e.code)
        except Exception as e:
            self.reply(502, 'relay error: %s' % type(e).__name__)
    def log_message(self, *a): pass

if __name__ == '__main__':
    ap = argparse.ArgumentParser(); ap.add_argument('--bind', default='0.0.0.0'); ap.add_argument('--port', type=int, default=8090)
    a = ap.parse_args()
    print('Auroura Lumi AI relay (%s) on %s:%d' % (os.environ.get('AI_PROVIDER', 'mock'), a.bind, a.port))
    http.server.ThreadingHTTPServer((a.bind, a.port), Relay).serve_forever()
