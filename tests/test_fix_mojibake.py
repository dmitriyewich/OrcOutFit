"""Regression tests for the optional source encoding repair utility.
Run: python -m pip install ftfy && python -m unittest discover -s tests -p test_fix_mojibake.py
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from tools.fix_mojibake import fix_file_bytes, fix_text_content


class EncodingRepairTests(unittest.TestCase):
    def test_legitimate_cyrillic_is_unchanged(self):
        clean = "Рёбра — кости; нормальный русский текст.\n"
        self.assertEqual(fix_text_content(clean), clean)

    def test_real_mojibake_and_bom_crlf(self):
        good = "Привет".encode("utf-8")
        damaged = good.decode("cp1251").encode("utf-8")
        raw = b"\xef\xbb\xbf// " + damaged + b"\r\n"
        self.assertEqual(fix_file_bytes(raw), b"\xef\xbb\xbf// " + good + b"\r\n")

    def test_dry_run_and_explicit_apply(self):
        script = Path(__file__).resolve().parents[1] / "tools" / "fix_mojibake.py"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "tools").mkdir()
            (root / "source").mkdir()
            copy = root / "tools" / script.name
            copy.write_bytes(script.read_bytes())
            source = root / "source" / "sample.cpp"
            original = "Привет".encode().decode("cp1251").encode()
            source.write_bytes(original)
            subprocess.run([sys.executable, str(copy)], check=True)
            self.assertEqual(source.read_bytes(), original)
            subprocess.run([sys.executable, str(copy), "--apply"], check=True)
            self.assertEqual(source.read_text(), "Привет")


if __name__ == "__main__":
    unittest.main()
