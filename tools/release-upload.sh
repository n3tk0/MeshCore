#!/usr/bin/env bash
# Publish a GitHub release with many files without tripping GitHub's secondary rate limit:
#   tools/release-upload.sh <tag> <target sha> <title> <body file> <dir with the files>
# The release is made (or found again, on a re-run) as a draft, the files go up one at a time with a pause,
# a failed upload is retried with a growing wait (rate limit: ~80 writes a minute, ~500 an hour), files already
# there with the same size are skipped, and only when every file is up does the release stop being a draft
# (not marked Latest). Needs gh with GH_TOKEN (contents: write) and GH_REPO or a checkout.
set -euo pipefail
TAG=$1 SHA=$2 TITLE=$3 BODY=$4 DIR=$5
PAUSE=${RELEASE_UPLOAD_PAUSE:-1}   # seconds between uploads
TRIES=${RELEASE_UPLOAD_TRIES:-8}

retry() {  # retry <what> <command...>
  local what=$1 n=1 wait; shift
  until "$@"; do
    [ "$n" -ge "$TRIES" ] && { echo "::error::$what failed $TRIES times"; return 1; }
    wait=$((60 * n))
    echo "::warning::$what failed (try $n of $TRIES), waiting ${wait}s"
    sleep "$wait"; n=$((n + 1))
  done
}

# nothing to upload: stop before a release is made
nfiles=0
for f in "$DIR"/*; do [ -f "$f" ] && nfiles=$((nfiles + 1)); done
if [ "$nfiles" -eq 0 ]; then echo "::error::no files in $DIR"; exit 1; fi

exists=0
if info=$(gh release view "$TAG" --json isDraft,targetCommitish --jq '"\(.isDraft)\t\(.targetCommitish)"' 2>/dev/null); then
  exists=1
  IFS=$'\t' read -r is_draft target <<< "$info"
  # a draft left by a run for another commit: start over, its files are not these
  if [ "$is_draft" = "true" ] && [ "$target" != "$SHA" ]; then
    echo "draft $TAG targets $target, not $SHA: deleting it"
    retry "delete draft $TAG" gh release delete "$TAG" --yes
    exists=0
  fi
fi
if [ "$exists" -eq 1 ]; then
  echo "release $TAG exists: adding the missing files"
  retry "notes of $TAG" gh release edit "$TAG" --title "$TITLE" --notes-file "$BODY"
else
  retry "draft $TAG" gh release create "$TAG" --draft --target "$SHA" --title "$TITLE" --notes-file "$BODY"
fi

# name<TAB>size of what is up already (a re-run after a failure skips those)
declare -A HAVE=()
while IFS=$'\t' read -r name size; do
  [ -n "$name" ] && HAVE[$name]=$size
done < <(gh release view "$TAG" --json assets --jq '.assets[] | "\(.name)\t\(.size)"')

total=0 sent=0
for f in "$DIR"/*; do
  [ -f "$f" ] || continue
  total=$((total + 1))
  name=$(basename "$f")
  size=$(stat -c %s "$f")
  if [ "${HAVE[$name]:-}" = "$size" ]; then continue; fi
  retry "upload $name" gh release upload "$TAG" "$f" --clobber
  sent=$((sent + 1))
  sleep "$PAUSE"
done
echo "$sent uploaded, $((total - sent)) already there, $total files"

# every file up: publish (this creates the tag at $SHA)
up=$(gh release view "$TAG" --json assets --jq '.assets | length')
if [ "$up" -lt "$total" ]; then echo "::error::only $up of $total files on the release"; exit 1; fi
retry "publish $TAG" gh release edit "$TAG" --draft=false --latest=false
gh release view "$TAG" --json url --jq .url
