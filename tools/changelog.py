#!/usr/bin/env python3
"""What is new in a release, from CHANGELOG.md (its lines are added by the PRs, see its first lines).

  tools/changelog.py body  --tag <tag> --part <part> [--part ...]   "What's new" of a release page (Markdown, BG + EN)
  tools/changelog.py json  --tag <tag> --part <part> [--part ...]   the same for ota-manifest.json ("changes"), with the
                                                                    earlier releases, so the app can add up what a
                                                                    device several releases behind gets
  tools/changelog.py check --base <ref> --pr <number>               a PR has its line (its description in $PR_BODY)

A release's changes are the lines that CHANGELOG.md did not have at the previous release tag of the same part, so
nothing in the file has to be moved or renamed when a release is made. A line is told by its PR number and part: a
corrected text does not come out again as new. <tag> is the release being made (it may not exist yet) or, for the
builds by hand, their name (boards-56) and for a few boards theirs (xiao-repeater-v1.2): their changes are those since the last full release.
Needs the tags and their history: actions/checkout with fetch-depth: 0.
"""
import argparse
import json
import os
import re
import subprocess
import sys

FILE = "CHANGELOG.md"
# part -> the tags of its releases (git for-each-ref patterns). Only those of all its boards: xiao-repeater-* and
# faketec-* (a few boards) have the changes since the last full release, but the next full one must not count from them
PARTS = {
    "repeater": ["repeaters-v*", "repeater-v*"],
    "companion": ["companions-v*", "companion-v*"],
    "room": ["room-server-*", "room-web-*"],
    "app": ["lora-ota-app-v*"],
    "bootloader": ["bootloader-v*"],
    "l2pro": ["l2pro-v*"],
    "tdisplay": ["tdisplay-p4-v*"],
    "windows": ["windows-app-v*"],
    "mppt": ["solar-smart-mppt-fw-v*"],
}
MAX_RELEASES = 15   # how many releases back the json goes

ENTRY = re.compile(r"^- ((?:\[[a-z0-9]+\] ?)+)#(\d+) (\S.*)$")
ENGLISH = re.compile(r"^  EN: (\S.*)$")
OPT_OUT = re.compile(r"^\W*changelog\W*:\W*(няма|none)\b", re.IGNORECASE | re.MULTILINE)


class Entry:
    def __init__(self, pr, parts, bg, en):
        self.pr, self.parts, self.bg, self.en = pr, parts, bg, en


def parse(text):
    """(entries, errors); a line that starts a list item with a [ but is no entry is an error, not skipped."""
    entries, errors, fenced = [], [], False
    lines = text.splitlines()
    for i, line in enumerate(lines):
        if line.startswith("```"):
            fenced = not fenced
        if fenced or not re.match(r"^\s*[-*]\s*\[", line):
            continue
        m = ENTRY.match(line)
        if not m:
            errors.append((i + 1, "expected: - [part] #<PR number> <text>"))
            continue
        parts = re.findall(r"\[([a-z0-9]+)\]", m.group(1))
        unknown = [p for p in parts if p not in PARTS]
        if unknown:
            errors.append((i + 1, f"unknown part {', '.join(unknown)} (known: {', '.join(PARTS)})"))
            continue
        en = ENGLISH.match(lines[i + 1]) if i + 1 < len(lines) else None
        if not en:
            errors.append((i + 1, "the next line must be the English text: two spaces, EN: <text>"))
            continue
        entries.append(Entry(int(m.group(2)), parts, m.group(3).strip(), en.group(1).strip()))
    return entries, errors


def git(*args, check=True):
    r = subprocess.run(["git", *args], capture_output=True, encoding="utf-8")
    if r.returncode != 0:
        if check:
            raise SystemExit(f"changelog: git {' '.join(args)}: {r.stderr.strip()}")
        return None
    return r.stdout


def entries_at(ref):
    """The entries of CHANGELOG.md at a ref; None when it had no such file yet."""
    if not git("ls-tree", "--name-only", ref, "--", FILE).strip():
        return None
    return parse(git("show", f"{ref}:{FILE}"))[0]


def version_of(tag):
    """repeaters-v1.19.0-r12 -> v1.19.0-r12, as the firmware says it; a name with no version stays, and so does the tag of a
    release of a few boards (its version may be a full release's too; the app does the same, WhatsNew.version)."""
    if re.match(r"(xiao-repeater|faketec)-", tag):
        return tag
    m = re.search(r"-(v\d.*)$", tag)
    return m.group(1) if m else tag


def release_tags(part, tag):
    """The earlier releases of a part that this commit contains, newest first."""
    out = git("-c", "versionsort.suffix=-", "for-each-ref", "--merged", "HEAD", "--sort=-version:refname", "--sort=-creatordate",
              "--format=%(refname:strip=2)", *[f"refs/tags/{p}" for p in PARTS[part]])
    tags = [t for t in out.split() if t != tag]
    if part == "app" and "-" not in version_of(tag):
        # the changes of 0.3.2 are those since 0.3.1, not since a test build 0.3.1-build.250
        tags = [t for t in tags if "-" not in version_of(t)]
    return tags


def sections(part, tag, limit=MAX_RELEASES):
    """[(release, its new entries)], newest first; the first is the release being made."""
    refs = [("HEAD", tag)] + [(f"refs/tags/{t}", t) for t in release_tags(part, tag)[:limit]]
    at = [entries_at(ref) for ref, _ in refs]
    now = {}   # the newest text of every line (corrections)
    for e in at[0] or []:
        if part in e.parts:
            now.setdefault(e.pr, []).append(e)
    out = []
    for i, (_, name) in enumerate(refs):
        if i == len(refs) - 1 and i == limit:
            break   # only there to compare with
        older = {e.pr for e in (at[i + 1] or []) if part in e.parts} if i + 1 < len(refs) else set()
        prs = list(dict.fromkeys(e.pr for e in at[i] or [] if part in e.parts and e.pr not in older))
        new = []
        for pr in prs:
            new += now.get(pr) or [e for e in at[i] if e.pr == pr and part in e.parts]
        out.append((name, new))
    return out


def need_history():
    if git("rev-parse", "--is-shallow-repository").strip() == "true":
        raise SystemExit("changelog: a shallow clone has no earlier releases to compare with (fetch-depth: 0)")


def merged(entries):
    """[([PR numbers], bg, en)]: the same text of several PRs ("Bugfixes") once, after the described changes."""
    by_text = {}
    for e in entries:
        prs = by_text.setdefault((e.bg, e.en), [])
        if e.pr not in prs:
            prs.append(e.pr)
    out = [(prs, bg, en) for (bg, en), prs in by_text.items()]
    return sorted(out, key=lambda x: x[2].rstrip(".").lower() == "bugfixes")


def body(tag, parts):
    new, previous = [], []
    for part in parts:
        s = sections(part, tag, 1)
        previous += release_tags(part, tag)[:1]
        new += s[0][1]
    new = [(", ".join(f"#{n}" for n in prs), bg, en) for prs, bg, en in merged(sorted(new, key=lambda e: -e.pr))]
    since = ", ".join(dict.fromkeys(previous))
    out = ["## Какво е ново", ""]
    out += [f"- {bg} ({prs})" for prs, bg, _ in new] or ["Няма описани промени" + (f" след {since}." if since else ".")]
    out += ["", "## What's new", ""]
    out += [f"- {en} ({prs})" for prs, _, en in new] or ["No changes described" + (f" since {since}." if since else ".")]
    return "\n".join(out)


def as_json(tag, parts):
    return {part: [{"version": version_of(name),
                    "changes": [{"pr": prs[0], "bg": bg, "en": en} for prs, bg, en in merged(new)]}
                   for name, new in sections(part, tag)] for part in parts}


def check(base, pr, description):
    """The reasons a PR is not in order (empty: it is)."""
    with open(FILE, encoding="utf-8") as f:
        entries, errors = parse(f.read())
    problems = [f"{FILE}:{n}: {why}" for n, why in errors]
    before = entries_at(base) or []
    lost = sorted({(e.pr, p) for e in before for p in e.parts} - {(e.pr, p) for e in entries for p in e.parts})
    if lost:
        problems.append("lines of other PRs are gone (a merge conflict?): " + ", ".join(f"#{n} [{p}]" for n, p in lost))
    description = re.sub(r"<!--.*?-->", "", description, flags=re.DOTALL)
    if not any(e.pr == pr for e in entries) and not OPT_OUT.search(description):
        problems.append(f"no line for this PR in {FILE}. Add at its top:\n"
                        f"    - [repeater] #{pr} Какво се променя за потребителя.\n"
                        f"      EN: What changes for the user.\n"
                        f"  or, when nothing changes for the user, write in the PR's description: Changelog: няма")
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("body", "json"):
        p = sub.add_parser(name)
        p.add_argument("--tag", required=True)
        p.add_argument("--part", required=True, action="append", choices=list(PARTS))
    p = sub.add_parser("check")
    p.add_argument("--base", required=True)
    p.add_argument("--pr", required=True, type=int)
    a = ap.parse_args()
    top = git("rev-parse", "--show-toplevel").strip()
    os.chdir(top)
    if a.cmd == "check":
        problems = check(a.base, a.pr, os.environ.get("PR_BODY", ""))
        for x in problems:
            print("::error::" + x.replace("%", "%25").replace("\n", "%0A") if os.environ.get("GITHUB_ACTIONS") else x)
        if not problems:
            print("changelog: OK")
        return 1 if problems else 0
    need_history()
    if a.cmd == "body":
        print(body(a.tag, a.part))
    else:
        print(json.dumps(as_json(a.tag, a.part), ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
