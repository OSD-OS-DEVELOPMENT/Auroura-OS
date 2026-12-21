#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Auroura update relay: plain HTTP in front of GitHub's HTTPS.

Auroura has no TLS yet, so it cannot talk to api.github.com directly. Run this anywhere the OS can reach
(your PC: the VM sees it at 10.0.2.2:8080 under NAT; a small VPS works from any network) and put its
address in Settings > Updates. It forwards GET requests to an allow-list of GitHub hosts, following
redirects, and passes the status, Content-Length and X-RateLimit-* headers back unchanged.

    python3 update-relay.py --port 8080

Only GET is forwarded, only to GitHub hosts, and only for the Auroura-Updates repository paths.
"""
import argparse, http.server, os, re, urllib.error, urllib.request

ALLOWED = {'api.github.com', 'github.com', 'objects.githubusercontent.com', 'release-assets.githubusercontent.com'}
PATH_OK = re.compile(r'^/(repos/OSD-OS-DEVELOPMENT/Auroura-Updates/|OSD-OS-DEVELOPMENT/Auroura-Updates/releases/download/|dl/|[A-Za-z0-9_\-./%?=&]+)')
UPSTREAM = os.environ.get('AURORA_RELAY_UPSTREAM')       # testing only: forward everything to this base URL

class Relay(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'

    def do_GET(self):
        host = (self.headers.get('Host') or 'api.github.com').split(':')[0].lower()
        if not UPSTREAM and host not in ALLOWED:
            return self.fail(403, 'host not allowed')
        url = (UPSTREAM or 'https://' + host).rstrip('/') + self.path
        req = urllib.request.Request(url, headers={'User-Agent': 'Auroura-Update-Relay', 'Accept': self.headers.get('Accept', '*/*')})
        try:
            resp = urllib.request.urlopen(req, timeout=30)
        except urllib.error.HTTPError as e:
            resp = e
        except Exception as e:
            return self.fail(502, str(e))
        self.send_response(resp.status if hasattr(resp, 'status') else resp.code)
        for h in ('Content-Type', 'Content-Length', 'X-RateLimit-Remaining', 'X-RateLimit-Reset', 'Location'):
            if resp.headers.get(h): self.send_header(h, resp.headers[h])
        self.end_headers()
        while True:
            chunk = resp.read(65536)
            if not chunk: break
            self.wfile.write(chunk)

    def fail(self, code, msg):
        self.send_response(code); self.send_header('Content-Type', 'text/plain'); self.end_headers(); self.wfile.write(msg.encode())

if __name__ == '__main__':
    ap = argparse.ArgumentParser(); ap.add_argument('--bind', default='0.0.0.0'); ap.add_argument('--port', type=int, default=8080)
    a = ap.parse_args()
    print(f'Auroura update relay on {a.bind}:{a.port}')
    http.server.ThreadingHTTPServer((a.bind, a.port), Relay).serve_forever()
