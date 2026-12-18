"""Serve the interactive EP1 leaderboard & 3D replay portal locally.

Usage:
    python scripts/serve_portal.py
    python scripts/serve_portal.py --port 8080 --no-open
"""
import argparse
import functools
import http.server
import socketserver
import webbrowser
from pathlib import Path

DOCS_DIR = Path(__file__).resolve().parents[1] / "docs"


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--no-open", action="store_true")
    args = ap.parse_args()

    handler = functools.partial(QuietHandler, directory=str(DOCS_DIR))
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.TCPServer((args.host, args.port), handler) as httpd:
        url = f"http://{args.host}:{args.port}/index.html"
        print(f"Serving EP1 Portal from {DOCS_DIR}")
        print(f"Open: {url}")
        print("Press Ctrl+C to stop.")
        if not args.no_open:
            webbrowser.open(url)
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            print("\nStopped.")


if __name__ == "__main__":
    main()
