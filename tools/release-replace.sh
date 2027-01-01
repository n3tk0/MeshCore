#!/usr/bin/env bash
# The two ends of building a published release again under the same version ("replace" of Build Companion Firmwares):
#   tools/release-replace.sh check  <tag> <version> <targets-file> <dir>
#     before the upload: every board of <targets-file> that the release has files of (SHA256SUMS on it) must be in <dir>,
#     or nothing is replaced: a board that failed to build now would otherwise lose the file it has
#   tools/release-replace.sh finish <tag> <sha> <dir>
#     after tools/release-upload.sh put the new files up: the tag moves to the commit they are from (tools/changelog.py
#     compares with it at the next release), then the files that are not in <dir> are deleted from the release
# Until "finish" the old files stay, so a broken-off run loses nothing; a re-run of the job goes on from there.
# Needs gh with GH_TOKEN (contents: write) and GH_REPO.
set -euo pipefail
PAUSE=${RELEASE_UPLOAD_PAUSE:-1}
TRIES=${RELEASE_UPLOAD_TRIES:-5}

retry() {  # retry <what> <command...>
  local what=$1 n=1; shift
  until "$@"; do
    [ "$n" -ge "$TRIES" ] && { echo "::error::$what failed $TRIES times" >&2; return 1; }
    echo "::warning::$what failed (try $n of $TRIES)" >&2
    sleep "$((PAUSE * 60 * n))"; n=$((n + 1))
  done
}

delete_asset() {  # one that is gone already is fine: GitHub can answer with an error and have deleted it all the same
  local out
  out=$(gh api -X DELETE "repos/{owner}/{repo}/releases/assets/$1" 2>&1) || grep -q "HTTP 404" <<< "$out" || { echo "$out" >&2; return 1; }
}

case "${1:-}" in
check)
  TAG=$2 VERSION=$3 TARGETS=$4 DIR=$5
  old=$(retry "SHA256SUMS of $TAG" gh release download "$TAG" --pattern SHA256SUMS --output -)
  lost=()
  while IFS= read -r env; do
    [ -n "$env" ] || continue
    if grep -qF "  $env-$VERSION-" <<< "$old" && ! compgen -G "$DIR/$env-$VERSION-*" >/dev/null; then lost+=("$env"); fi
  done < "$TARGETS"
  if [ ${#lost[@]} -gt 0 ]; then
    echo "::error::$TAG is left as it is, these boards did not build now: ${lost[*]}"
    exit 1
  fi
  echo "every board of $TAG is built again"
  ;;
finish)
  TAG=$2 SHA=$3 DIR=$4
  [ -s "$DIR/SHA256SUMS" ] || { echo "::error::no SHA256SUMS in $DIR"; exit 1; }
  RID=$(retry "release $TAG" gh api "repos/{owner}/{repo}/releases/tags/$TAG" --jq .id)
  # the whole list first: deleting while paging would skip files
  list="" page=1
  while :; do
    out=$(retry "assets of $TAG" gh api "repos/{owner}/{repo}/releases/$RID/assets?per_page=100&page=$page" --jq '.[] | "\(.id)\t\(.name)"')
    [ -z "$out" ] && break
    list+="$out"$'\n'
    page=$((page + 1))
  done
  names=$(cut -f2 <<< "$list")
  # nothing goes before everything new is there
  for f in "$DIR"/*; do
    grep -qxF "$(basename "$f")" <<< "$names" ||
      { echo "::error::$(basename "$f") is not on $TAG: nothing deleted"; exit 1; }
  done
  retry "tag $TAG" gh api -X PATCH "repos/{owner}/{repo}/git/refs/tags/$TAG" -f sha="$SHA" -F force=true --jq .object.sha
  gone=0
  while IFS=$'\t' read -r id name; do
    [ -n "$name" ] && [ ! -e "$DIR/$name" ] || continue
    retry "delete $name" delete_asset "$id"
    gone=$((gone + 1))
    sleep "$PAUSE"
  done <<< "$list"
  echo "$gone old files deleted, $(cut -f1 <<< "$list" | grep -c .) were there"
  ;;
*) sed -n '2,11p' "$0" >&2; exit 2 ;;
esac
