"""Export a single standalone HTML file, including local assets and gzipped replay."""
import argparse
import base64
import gzip
from pathlib import Path
import re

VIEWER = Path(__file__).resolve().parents[1] / "viewer"


def export(source, target, flat=False):
    source, target = Path(source), Path(target)
    page = (VIEWER / ("player2d.html" if flat else "player.html")).read_text("utf8")

    def inline(match):
        js = (VIEWER / match[1]).read_text("utf8")
        return "<script>" + js.replace("</script", r"<\/script") + "</script>"

    raw = source.read_bytes()
    if not raw.startswith(b"\x1f\x8b"):
        raw = gzip.compress(raw, compresslevel=5, mtime=0)
    page = re.sub(r'<script src="([\w./-]+)"></script>', inline, page)
    page = page.replace('id="embedded">', 'id="embedded">' + base64.b64encode(raw).decode("ascii"))
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(page, encoding="utf8")
    return target


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("replay", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--2d", action="store_true", dest="flat")
    args = cli.parse_args()
    print(export(args.replay, args.output, args.flat))
