"""Fix UTF-8 / Windows-1251 mojibake in project source (comments and strings)."""
import argparse
import os
import stat
import sys
import tempfile
from pathlib import Path

try:
    import ftfy
except ImportError:
    print("Run: py -3 -m pip install ftfy", file=sys.stderr)
    raise

# UTF-8 for "И" was split into broken sequence (see main.cpp line 2).
BROKEN_I = b"\xd0\xa0\xc2\x98"
FIXED_I = b"\xd0\x98"

def fix_text_content(text: str) -> str:
    lines_out = []
    for line in text.split("\n"):
        pure = line[:-1] if line.endswith("\r") else line
        trailing_r = "\r" if line.endswith("\r") else ""
        # Encoding-only repair avoids smart quotes/newline normalization and
        # preserves legitimate Cyrillic sequences such as "Рёбра".
        lines_out.append(ftfy.fix_encoding(pure) + trailing_r)
    return "\n".join(lines_out)


def fix_file_bytes(raw: bytes) -> bytes:
    bom = raw.startswith(b"\xef\xbb\xbf")
    b = raw[3:] if bom else raw
    b = b.replace(BROKEN_I, FIXED_I)
    text = b.decode("utf-8")
    out = fix_text_content(text)
    out_bytes = out.encode("utf-8")
    return (b"\xef\xbb\xbf" + out_bytes) if bom else out_bytes


def write_atomic(path: Path, data: bytes) -> None:
    fd, temp = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
        os.chmod(temp, stat.S_IMODE(path.stat().st_mode))
        os.replace(temp, path)
    finally:
        if os.path.exists(temp):
            os.unlink(temp)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apply", action="store_true", help="Write proposed repairs (default: report only)")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1] / "source"
    files = sorted(set(root.glob("*.cpp")) | set(root.glob("*.h")))
    if not files:
        print("No files matched.", file=sys.stderr)
        return 1
    changes = []
    for path in files:
        raw = path.read_bytes()
        new_raw = fix_file_bytes(raw)
        if new_raw != raw:
            changes.append((path, new_raw))
    for path, data in changes:
        if args.apply:
            write_atomic(path, data)
        print("fixed" if args.apply else "would fix", path.relative_to(root.parent))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
