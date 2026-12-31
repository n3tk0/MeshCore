#!/usr/bin/env python3
"""Add boards to a release that is already published (Build Companion / Repeater Firmwares with "add_missing").

  tools/release-add.py <old-dir> <out-dir> <commit>

old-dir: body.md, SHA256SUMS and ota-manifest.json (when it has one) as they are on the release now.
out-dir: the artifacts of the boards built now: firmware files, <env>.board.json (tools/board-info.sh), *.ota.json.
Afterwards out-dir holds the new firmware files and the merged ota-manifest.json and SHA256SUMS, ready for
tools/release-upload.sh, and old-dir/body.md is the new text: the boards leave "Not built", get their rows in the
tables, and a line says which commit they are from. Running it again on its own result changes nothing.
"""
import glob
import hashlib
import json
import os
import re
import sys

NOT_BUILT = "## Not built"
FOLD = "<details>"
LIMIT = 120000   # GitHub allows 125000 characters


def cell(text):
    return str(text or "").replace("|", "/")


def add_rows(lines, header, rows):
    """Put rows (env -> line) at the end of the table that starts with header; one that is there already stays."""
    if header not in lines:
        return
    end = lines.index(header) + 2
    while end < len(lines) and lines[end].startswith("|"):
        rows = {env: row for env, row in rows.items() if f"`{env}`" not in lines[end]}
        end += 1
    lines[end:end] = rows.values()


def new_body(body, boards, commit):
    lines = body.replace("\r\n", "\n").rstrip("\n").split("\n")
    envs = [b["env"] for b in boards]

    # out of "Not built"; the whole section goes with its last board
    start = next((i for i, l in enumerate(lines) if l.startswith(NOT_BUILT)), None)
    if start is not None:
        end = next((i for i in range(start + 1, len(lines)) if lines[i].startswith((FOLD, "## "))), len(lines))
        part = [l for l in lines[start:end] if not any(l.startswith("- ") and l.endswith(f"(`{e}`)") for e in envs)]
        lines[start:end] = part if any(l.startswith("- ") for l in part) else []

    note = f"Добавени по-късно / Added later ({commit}): " + ", ".join(f"`{e}`" for e in envs)
    fold = next((i for i, l in enumerate(lines) if l.startswith(FOLD)), len(lines))
    again = note in lines
    if not again:
        lines[fold:fold] = [note, ""]

    before = list(lines)
    add_rows(lines, "| Board | Env | Platform | Radio | Description |",
             {b["env"]: f"| {cell(b['title'])} | `{b['env']}` | {b.get('platform', '')} | {cell(b.get('radio'))} "
                        f"| {cell(b.get('description'))} |" for b in boards})
    added = len(lines) - len(before)
    add_rows(lines, "| Платка | Описание |",
             {b["env"]: f"| {cell(b['title'])} (`{b['env']}`) | {cell(b.get('description_bg'))} |" for b in boards})
    if len("\n".join(lines)) > LIMIT:
        lines, added = before, 0 if again else len(boards)   # no room for the rows: the note above names them, ota-manifest.json describes them

    def count(m):   # a board that is new in the repository since the release raises the total too
        built = int(m[2]) + added
        return f"{m[1]}{built} / {max(built, int(m[3]))}{m[4]}"
    for i, l in enumerate(lines):
        if l.startswith(FOLD):
            lines[i] = re.sub(r"(: )(\d+) / (\d+)(</summary>)", count, l)
            break
    return "\n".join(lines) + "\n"


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def main(old, out, commit):
    infos = sorted(glob.glob(os.path.join(glob.escape(out), "*.board.json")))
    boards = [load(p) for p in infos]
    if not boards:
        sys.exit("::error::no board built: nothing to add")

    entries = sorted(glob.glob(os.path.join(glob.escape(out), "*.ota.json")))
    if entries:
        path = os.path.join(old, "ota-manifest.json")
        manifest = load(path) if os.path.exists(path) else {"files": []}
        new = [load(p) for p in entries]
        envs = {e["env"] for e in new}
        # "changes" stays as the release had it
        manifest["files"] = [e for e in manifest["files"] if e["env"] not in envs] + new
        with open(os.path.join(out, "ota-manifest.json"), "w", encoding="utf-8") as f:
            json.dump(manifest, f, indent=2, ensure_ascii=False)
            f.write("\n")
    for p in infos + entries:
        os.remove(p)   # their content is in the manifest and the text now

    sums = {}
    with open(os.path.join(old, "SHA256SUMS"), encoding="utf-8") as f:
        for line in f:
            digest, sep, name = line.rstrip("\n").partition("  ")
            if sep:
                sums[name] = digest
    for name in os.listdir(out):
        if name != "SHA256SUMS":
            with open(os.path.join(out, name), "rb") as f:
                sums[name] = hashlib.sha256(f.read()).hexdigest()
    with open(os.path.join(out, "SHA256SUMS"), "w", encoding="utf-8") as f:
        f.writelines(f"{sums[name]}  {name}\n" for name in sorted(sums))

    path = os.path.join(old, "body.md")
    with open(path, encoding="utf-8", newline="") as f:
        body = f.read()
    with open(path, "w", encoding="utf-8") as f:
        f.write(new_body(body, boards, commit))
    print(f"adding {len(boards)}: " + ", ".join(b["env"] for b in boards))


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
