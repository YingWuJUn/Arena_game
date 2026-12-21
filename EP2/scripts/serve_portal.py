"""Serve only the static EP2 public pages and viewer on loopback."""
import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit, unquote
import webbrowser

ROOT = Path(__file__).resolve().parents[1]


class Pages(SimpleHTTPRequestHandler):
    def send_head(self):
        p = unquote(urlsplit(self.path).path)
        if p == "/":
            self.send_response(302)
            self.send_header("Location", "/docs/index.html")
            self.end_headers()
            return None
        public = (ROOT / p.lstrip("/")).resolve()
        if not any(public.is_relative_to(ROOT / d) for d in ("docs", "viewer", "characters", "results")):
            self.send_error(404)
            return None
        return super().send_head()


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", type=int, default=8000)
    args = cli.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", args.port), partial(Pages, directory=str(ROOT))) as server:
        url = f"http://127.0.0.1:{server.server_port}/"
        print(url, "  Ctrl+C 关闭")
        webbrowser.open(url)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
