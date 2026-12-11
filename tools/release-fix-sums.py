#!/usr/bin/env python3
"""Make SHA256SUMS and ota-manifest.json of a release list the files that are really on it.

  tools/release-fix-sums.py <assets.tsv> <SHA256SUMS> <ota-manifest.json>

assets.tsv: name<TAB>size<TAB>sha256:<hex> of every asset (GitHub's own digest of what is up; empty when GitHub
has none). A file is rewritten only when a hash or size in it differs; prints what changed. Used by
fix-release-checksums.yml when a file on a release was replaced without them (the app then says the download
does not match its checksum).
"""
import hashlib
import json
import os
import sys

FIELDS = (("dfu", "dfu_size", "dfu_sha256"), ("file", "size", "sha256"), ("rescue", "rescue_size", "rescue_sha256"))


def main(assets_path, sums_path, manifest_path):
    assets = {}   # name -> (size, sha256 hex), only assets with a digest
    present = set()
    with open(assets_path, encoding="utf-8") as f:
        for line in f:
            parts = line.rstrip("\n").split("\t")
            if not parts[0]:
                continue
            present.add(parts[0])
            if len(parts) >= 3 and parts[2].startswith("sha256:"):
                assets[parts[0]] = (int(parts[1]), parts[2][len("sha256:"):])

    def known(where, name):
        if name in assets:
            return True
        if name in present:
            print(f"::warning::{where}: {name} has no SHA256 from GitHub: left as it is")
        else:
            print(f"::warning::{where}: {name} is not on the release")
        return False

    changed = 0
    manifest_name = os.path.basename(manifest_path)
    with open(manifest_path, encoding="utf-8") as f:
        manifest = json.load(f)
    manifest_changed = False
    for entry in manifest.get("files", []):
        for name_key, size_key, sha_key in FIELDS:
            name = entry.get(name_key)
            if not name or not known(manifest_name, name):
                continue
            size, digest = assets[name]
            if entry.get(sha_key) != digest or entry.get(size_key) != size:
                print(f"{manifest_name}: {name} {str(entry.get(sha_key))[:12]} -> {digest[:12]}")
                entry[sha_key] = digest
                entry[size_key] = size
                changed += 1
                manifest_changed = True
    if manifest_changed:
        with open(manifest_path, "w", encoding="utf-8") as f:
            json.dump(manifest, f, indent=2, ensure_ascii=False)
            f.write("\n")
    # SHA256SUMS lists ota-manifest.json too: it must name the manifest as it is now
    with open(manifest_path, "rb") as f:
        assets[manifest_name] = (0, hashlib.sha256(f.read()).hexdigest())

    sums_name = os.path.basename(sums_path)
    with open(sums_path, encoding="utf-8") as f:
        lines = f.read().splitlines()
    sums_changed = False
    for i, line in enumerate(lines):
        digest, sep, name = line.partition("  ")
        if not sep or not known(sums_name, name):
            continue
        if assets[name][1] != digest:
            print(f"{sums_name}: {name} {digest[:12]} -> {assets[name][1][:12]}")
            lines[i] = f"{assets[name][1]}  {name}"
            changed += 1
            sums_changed = True
    if sums_changed:
        with open(sums_path, "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")
    print(f"{changed} entries changed")


if __name__ == "__main__":
    main(*sys.argv[1:4])
