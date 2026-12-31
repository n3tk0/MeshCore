#!/usr/bin/env python3
"""Tests of tools/release-add.py: python3 tools/test_release_add.py"""
import importlib.util
import json
import os
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("release_add", os.path.join(os.path.dirname(os.path.abspath(__file__)), "release-add.py"))
r = importlib.util.module_from_spec(spec)
spec.loader.exec_module(r)

BODY = """## New

## Not built / Не са компилирани

These boards failed:

- Board B (`b`)
- Board C (`c`)

<details><summary>Платки в това издание / Boards in this release: 1 / 3</summary>

| Board | Env | Platform | Radio | Description |
|---|---|---|---|---|
| Board A | `a` | nRF52 | SX1262 | x |

| Платка | Описание |
|---|---|
| Board A (`a`) | х |

</details>
"""


def board(env):
    return {"env": env, "title": f"Board {env.upper()}", "platform": "ESP32", "radio": "SX1262",
            "description": "one|two", "description_bg": "едно"}


class ReleaseAddTest(unittest.TestCase):
    def test_one_of_two(self):
        t = r.new_body(BODY.replace("\n", "\r\n"), [board("b")], "abc1234")
        self.assertNotIn("- Board B", t)
        self.assertIn("- Board C (`c`)", t)
        self.assertIn("release: 2 / 3</summary>", t)
        self.assertIn("| x |\n| Board B | `b` | ESP32 | SX1262 | one/two |\n\n", t)
        self.assertIn("| х |\n| Board B (`b`) | едно |\n\n</details>", t)
        self.assertLess(t.index("(abc1234): `b`"), t.index("<details>"))

    def test_last_ones(self):
        t = r.new_body(BODY, [board("b"), board("c")], "abc1234")
        self.assertNotIn("Not built", t)
        self.assertIn("release: 3 / 3</summary>", t)
        self.assertEqual(t, r.new_body(t, [board("b"), board("c")], "abc1234"))

    def test_new_board_and_no_room(self):
        self.assertIn("release: 4 / 4</summary>", r.new_body(BODY, [board("b"), board("c"), board("d")], "abc1234"))
        limit, r.LIMIT = r.LIMIT, 10
        try:
            t = r.new_body(BODY, [board("b")], "abc1234")
            self.assertIn("release: 2 / 3</summary>", t)
            self.assertNotIn("| Board B", t)
            self.assertEqual(t, r.new_body(t, [board("b")], "abc1234"))
        finally:
            r.LIMIT = limit

    def test_files(self):
        with tempfile.TemporaryDirectory() as d:
            old, out = os.path.join(d, "old"), os.path.join(d, "out")
            os.mkdir(old)
            os.mkdir(out)

            def put(path, text):
                with open(path, "w", encoding="utf-8") as f:
                    f.write(text)
            put(f"{old}/body.md", BODY)
            put(f"{old}/SHA256SUMS", "11  a-v1.zip\n22  ota-manifest.json\n")
            put(f"{old}/ota-manifest.json", json.dumps({"files": [{"env": "a"}], "changes": {"x": 1}}))
            put(f"{out}/b-v1.zip", "b")
            put(f"{out}/b.board.json", json.dumps(board("b")))
            put(f"{out}/b-v1.ota.json", json.dumps({"env": "b", "dfu": "b-v1.zip"}))
            r.main(old, out, "abc1234")
            self.assertEqual(["SHA256SUMS", "b-v1.zip", "ota-manifest.json"], sorted(os.listdir(out)))
            m = r.load(f"{out}/ota-manifest.json")
            self.assertEqual((["a", "b"], {"x": 1}), ([e["env"] for e in m["files"]], m["changes"]))
            with open(f"{out}/SHA256SUMS", encoding="utf-8") as f:
                sums = dict(reversed(l.split()) for l in f)
            self.assertEqual("11", sums["a-v1.zip"])
            self.assertEqual({"a-v1.zip", "b-v1.zip", "ota-manifest.json"}, set(sums))
            self.assertNotEqual("22", sums["ota-manifest.json"])


if __name__ == "__main__":
    unittest.main()
