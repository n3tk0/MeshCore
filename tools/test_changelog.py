#!/usr/bin/env python3
"""Tests of tools/changelog.py on a made-up repository: python3 tools/test_changelog.py"""
import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import changelog as c


def line(pr, parts, text):
    return "- " + " ".join(f"[{p}]" for p in parts.split()) + f" #{pr} {text}\n  EN: {text} en\n"


class ChangelogTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(self.dir.name)
        self.clock = 1_700_000_000
        self.git("init", "-q", "-b", "main")

    def git(self, *a):
        self.clock += 60
        d = f"{self.clock} +0000"
        subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false", *a], check=True,
                       capture_output=True, env={**os.environ, "GIT_COMMITTER_DATE": d, "GIT_AUTHOR_DATE": d})

    def commit(self, text, *tags):
        if text is not None:
            with open(c.FILE, "w", encoding="utf-8") as f:
                f.write("# Changelog\n```\n- [repeater] #N example\n```\n" + text)
            self.git("add", "-A")
        self.git("commit", "-q", "--allow-empty", "-m", "x")
        for t in tags:
            self.git("tag", t)

    def prs(self, part, tag):
        return [(n, [e.pr for e in new]) for n, new in c.sections(part, tag)]

    def test_each_part_counts_from_its_own_release(self):
        one, two, three = line(1, "repeater app", "a"), line(2, "companion", "b"), line(3, "repeater", "c")
        self.commit(None, "repeaters-v1.0-r1", "companions-v1.0-c1")
        self.commit(two + one, "repeaters-v1.0-r2")
        self.commit(three + two + one)
        self.assertEqual(self.prs("repeater", "repeaters-v1.0-r3"),
                         [("repeaters-v1.0-r3", [3]), ("repeaters-v1.0-r2", [1]), ("repeaters-v1.0-r1", [])])
        self.assertEqual(self.prs("companion", "companions-v1.0-c2"), [("companions-v1.0-c2", [2]), ("companions-v1.0-c1", [])])
        # the tag of the release being made may be there already (a pushed tag, a re-run)
        self.git("tag", "repeaters-v1.0-r3")
        self.assertEqual(self.prs("repeater", "repeaters-v1.0-r3")[0], ("repeaters-v1.0-r3", [3]))
        # a build by hand: since the last full release
        self.commit(line(4, "repeater", "d") + three + two + one)
        self.assertEqual(self.prs("repeater", "boards-7")[0], ("boards-7", [4]))

    def test_a_corrected_text_is_not_new_and_shows_corrected(self):
        self.commit(None, "repeaters-v1.0-r1")
        self.commit(line(1, "repeater", "typo"), "repeaters-v1.0-r2")
        self.commit(line(1, "repeater", "fixed"))
        s = c.sections("repeater", "repeaters-v1.0-r3")
        self.assertEqual(s[0][1], [])
        self.assertEqual([e.bg for e in s[1][1]], ["fixed"])
        self.assertIn("No changes described since repeaters-v1.0-r2.", c.body("repeaters-v1.0-r3", ["repeater"]))

    def test_app_release_passes_over_test_builds(self):
        self.commit(None, "lora-ota-app-v0.3.1")
        self.commit(line(1, "app", "a"), "lora-ota-app-v0.3.1-build.9")
        self.commit(line(2, "app", "b") + line(1, "app", "a"))
        self.assertEqual(self.prs("app", "lora-ota-app-v0.3.2")[0][1], [2, 1])
        self.assertEqual(self.prs("app", "lora-ota-app-v0.3.1-build.10")[0][1], [2])

    def test_a_release_of_a_few_boards_is_no_step_for_the_full_ones(self):
        self.commit(None, "repeaters-v1.0-r1")
        self.commit(line(1, "repeater", "a"), "xiao-repeater-v1.0-r2")
        self.commit(line(2, "repeater", "b") + line(1, "repeater", "a"))
        self.assertEqual(self.prs("repeater", "repeaters-v1.0-r2"), [("repeaters-v1.0-r2", [2, 1]), ("repeaters-v1.0-r1", [])])
        self.assertEqual(self.prs("repeater", "xiao-repeater-v1.0-r3")[0], ("xiao-repeater-v1.0-r3", [2, 1]))
        self.assertEqual(c.as_json("xiao-repeater-v1.0-r3", ["repeater"])["repeater"][0]["version"], "xiao-repeater-v1.0-r3")

    def test_the_final_release_is_newer_than_its_test_builds(self):
        self.commit(None, "lora-ota-app-v0.3.1", "lora-ota-app-v0.3.1-build.9", "lora-ota-app-v0.3.0")
        self.assertEqual(c.release_tags("app", "lora-ota-app-v0.3.2-build.1"),
                         ["lora-ota-app-v0.3.1", "lora-ota-app-v0.3.1-build.9", "lora-ota-app-v0.3.0"])

    def test_json_goes_back_a_fixed_number_of_releases(self):
        text = ""
        for n in range(1, c.MAX_RELEASES + 4):
            text = line(n, "repeater", "x") + text
            self.commit(text, f"repeaters-v1.0-r{n}")
        j = c.as_json("repeaters-v1.0-r99", ["repeater"])["repeater"]
        self.assertEqual(len(j), c.MAX_RELEASES)
        self.assertEqual(j[0], {"version": "v1.0-r99", "changes": []})
        self.assertTrue(all(len(r["changes"]) == 1 for r in j[1:]))

    def test_body_names_a_change_of_two_parts_once(self):
        self.commit(line(2, "repeater", "b") + line(1, "repeater companion", "a"))
        b = c.body("boards-1", ["repeater", "companion"])
        self.assertEqual(b, "## Какво е ново\n\n- b (#2)\n- a (#1)\n\n## What's new\n\n- b en (#2)\n- a en (#1)")

    def test_bugfixes_of_several_prs_are_one_line_at_the_end(self):
        fixes = [f"- [repeater] #{n} Bugfixes\n  EN: Bugfixes\n" for n in (3, 1)]
        self.commit(fixes[0] + line(2, "repeater", "b") + fixes[1])
        self.assertTrue(c.body("boards-1", ["repeater"]).startswith("## Какво е ново\n\n- b (#2)\n- Bugfixes (#3, #1)\n\n"))
        self.assertEqual([x["bg"] for x in c.as_json("boards-1", ["repeater"])["repeater"][0]["changes"]], ["b", "Bugfixes"])

    def test_check(self):
        old = line(1, "repeater", "a")
        self.commit(old)
        self.assertEqual(c.check("HEAD", 1, ""), [])
        self.assertIn("no line for this PR", c.check("HEAD", 2, "text")[0])
        self.assertEqual(c.check("HEAD", 2, "## What\r\n**Changelog:** няма\r\n"), [])
        self.assertEqual(c.check("HEAD", 2, "Changelog: none"), [])
        self.assertEqual(len(c.check("HEAD", 2, "<!-- Changelog: няма -->")), 1)
        self.assertEqual(len(c.check("HEAD", 2, "we could write Changelog: няма here")), 1)
        with open(c.FILE, "w", encoding="utf-8") as f:
            f.write(line(2, "repeater", "b"))
        self.assertIn("#1 [repeater]", c.check("HEAD", 2, "")[0])
        for bad in ("- [repeater] 2 no hash\n  EN: x\n", "- [reapeter] #2 x\n  EN: x\n", "- [repeater] #2 only bg\n", "- [Repeater] #2 x\n  EN: x\n"):
            with open(c.FILE, "w", encoding="utf-8") as f:
                f.write(old + bad)
            self.assertTrue(any(c.FILE + ":3" in p for p in c.check("HEAD", 2, "Changelog: none")), bad)


if __name__ == "__main__":
    unittest.main()
