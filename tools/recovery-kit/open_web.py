# SPDX-License-Identifier: GPL-3.0-only
"""Fallback for browsers restricting Web MIDI on file URLs. Serve only the bundled HTML."""
import secrets
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

PAGE = Path(__file__).resolve().parents[1] / "Recovery.html"


class Page(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.headers.get("Host") != self.server.host or self.path != self.server.path:
            self.send_error(404)
            return
        body = PAGE.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type","text/html; charset=utf-8")
        self.send_header("Content-Length",str(len(body)))
        self.send_header("Cache-Control","no-store")
        self.send_header("Referrer-Policy","no-referrer")
        self.send_header("X-Frame-Options","DENY")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def serve():
    server = ThreadingHTTPServer(("127.0.0.1",0),Page)
    server.host = "127.0.0.1:" + str(server.server_port)
    server.path = "/" + secrets.token_hex(16)
    return server


if __name__ == "__main__":
    with serve() as server:
        url = "http://" + server.host + server.path
        print("Chrome / Edge:",url,flush=True)
        webbrowser.open(url)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
