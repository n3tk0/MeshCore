#!/usr/bin/env python3
"""Make SHA256SUMS and ota-manifest.json of a release list the files that are really on it.

  tools/release-fix-sums.py <assets.tsv> <SHA256SUMS> <ota-manifest.json>

assets.tsv: name<TAB>size<TAB>sha256:<hex> of every asset (GitHub's own digest of what is up). Both files are
rewritten in place where a hash or size differs; prints what changed. Used by fix-release-checksums.yml when a
file on a release was replaced without them (the app then says the download does not match its checksum).
"""
import hashlib
import json
import os
import sys

FIELDS = (("dfu", "dfu_size", "dfu_sha256"), ("file", "size", "sha256"), ("rescue", "rescue_size", "rescue_sha256"))


def main(assets_path, sums_path, manifest_path):
    assets = {}
    for line in open(assets_path, encoding="utf-8"):
        parts = line.rstrip("\n").split("\t")
        if len(parts) < 3 or not parts[2].startswith("sha256:"):
            continue
        assets[parts[0]] = (int(parts[1]), parts[2][len("sha256:"):])
    changed = 0

    manifest = json.load(open(manifest_path, encoding="utf-8"))
    for entry in manifest.get("files", []):
        for name_key, size_key, sha_key in FIELDS:
            name = entry.get(name_key)
            if not name:
                continue
            if name not in assets:
                print(f"::warning::ota-manifest.json: {name} is not on the release")
                continue
            size, digest = assets[name]
            if entry.get(sha_key) != digest or entry.get(size_key) != size:
                print(f"ota-manifest.json: {name} {str(entry.get(sha_key))[:12]} -> {digest[:12]}")
                entry[sha_key] = digest
                entry[size_key] = size
                changed += 1
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2, ensure_ascii=False)
        f.write("\n")
    # SHA256SUMS lists ota-manifest.json too: it must name the manifest as it is now, not as it was
    with open(manifest_path, "rb") as f:
        manifest_name = os.path.basename(manifest_path)
        assets[manifest_name] = (0, hashlib.sha256(f.read()).hexdigest())

    out = []
    for line in open(sums_path, encoding="utf-8"):
        line = line.rstrip("\n")
        digest, sep, name = line.partition("  ")
        if sep and name in assets and assets[name][1] != digest:
            print(f"SHA256SUMS: {name} {digest[:12]} -> {assets[name][1][:12]}")
            line = f"{assets[name][1]}  {name}"
            changed += 1
        out.append(line)
    with open(sums_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")

    print(f"{changed} entries changed")


if __name__ == "__main__":
    main(*sys.argv[1:4])
