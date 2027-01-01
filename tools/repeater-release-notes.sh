#!/usr/bin/env bash
# The body of the "Build Repeater Firmwares" (and "Build Companion Firmwares") release, on stdout:
#   tools/repeater-release-notes.sh <out-dir> <targets-file> <tag>
# - <out-dir>: the downloaded artifacts: the firmware files <env>-<version>.* and <env>.board.json (tools/board-info.sh)
# - <targets-file>: every env that was to be built, one per line
# - <tag>: the release tag
# In this order: what is new since the previous release (CHANGELOG.md, tools/changelog.py), a link to the instructions
# and the full description (docs/release-notes/repeater.md at the tag), the boards that did not build (no file <env>-*
# in <out-dir>), and, folded, a table of every board that built (title, env, platform, radio, description) with the
# Bulgarian descriptions.
# RELEASE_ROLE=companion (default repeater): the companion's changes and docs/release-notes/companion.md instead.
# GitHub's limit for a release body is 125000 characters: the result is cut to fit, with a note.
OUT=$1
TARGETS=$2
TAG=$3
[ -d "$OUT" ] && [ -f "$TARGETS" ] && [ -n "$TAG" ] || { echo "usage: $0 <out-dir> <targets-file> <tag>" >&2; exit 2; }
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
TSV=${BOARDS_TSV:-$ROOT/docs/release-notes/boards.tsv}
LIMIT=${BODY_LIMIT:-120000}
REPO=${GITHUB_REPOSITORY:-n3tk0/MeshCore}
ROLE=${RELEASE_ROLE:-repeater}
case "$ROLE" in repeater|companion) ;; *) echo "repeater-release-notes: RELEASE_ROLE must be repeater or companion" >&2; exit 2 ;; esac

changes=$(cd "$ROOT" && python3 tools/changelog.py body --tag "$TAG" --part "$ROLE") || exit 1

built=()
failed=()
while IFS= read -r env; do
  [ -n "$env" ] || continue
  if compgen -G "$OUT/$env-*" >/dev/null; then built+=("$env"); else failed+=("$env"); fi
done < "$TARGETS"

# one JSON per built board (a board with files but no .board.json still gets a row, with its env as title)
infos=$(mktemp)
trap 'rm -f "$infos"' EXIT
for env in "${built[@]}"; do
  if [ -s "$OUT/$env.board.json" ] && jq -e . "$OUT/$env.board.json" >/dev/null 2>&1; then
    jq -c . "$OUT/$env.board.json"
  else
    jq -cn --arg e "$env" '{env: $e, title: $e, platform: "", radio: "", description: "", description_bg: ""}'
  fi
done > "$infos"

title_of() {   # the hand-written title of an env (a companion: its board's repeater title + link), else the env
  local t base link
  t=$(awk -F'\t' -v e="$1" '$1 == e && $2 != "" { print $2; exit }' "$TSV" 2>/dev/null)
  if [ -z "$t" ] && [[ "$1" =~ ^(.+)_companion_radio_([A-Za-z0-9]+)$ ]]; then
    base=${BASH_REMATCH[1]}
    case "${BASH_REMATCH[2],,}" in ble) link=Bluetooth ;; usb) link=USB ;; wifi) link=Wi-Fi ;; *) link=${BASH_REMATCH[2]} ;; esac
    t=$(awk -F'\t' -v e="${base,,}_repeater" 'tolower($1) == e && $2 != "" { print $2; exit }' "$TSV" 2>/dev/null)
    [ -n "$t" ] && t="$t · $link"
  fi
  printf '%s' "${t:-$1}"
}

# the boards that failed: never cut, and not inside the fold
not_built() {
  [ ${#failed[@]} -gt 0 ] || return 0
  echo
  echo "## Not built / Не са компилирани"
  echo
  echo "These boards failed to build in this run and have no files here / Тези платки не се компилираха и нямат файлове в това издание:"
  echo
  for env in "${failed[@]}"; do echo "- $(title_of "$env") (\`$env\`)"; done
}

head_part() {
  printf '%s\n' "$changes"
  echo
  echo "**[Инструкции и пълно описание / Instructions and full description](https://github.com/$REPO/blob/$TAG/docs/release-notes/$ROLE.md)**"
  not_built
  echo
}

boards_part() {
  echo "<details><summary>Платки в това издание / Boards in this release: ${#built[@]} / $(grep -c . "$TARGETS")</summary>"
  echo
  echo "| Board | Env | Platform | Radio | Description |"
  echo "|---|---|---|---|---|"
  jq -rs 'sort_by([.platform, (.title | ascii_downcase)]) | .[]
          | "| \(.title | gsub("\\|"; "/")) | `\(.env)` | \(.platform) | \(.radio | gsub("\\|"; "/")) | \(.description | gsub("\\|"; "/")) |"' "$infos"
  if [ "${NO_BG_TABLE:-0}" != "1" ]; then
    echo
    echo "| Платка | Описание |"
    echo "|---|---|"
    jq -rs 'sort_by([.platform, (.title | ascii_downcase)]) | .[]
            | "| \(.title | gsub("\\|"; "/")) (`\(.env)`) | \(.description_bg | gsub("\\|"; "/")) |"' "$infos"
  fi
}

top=$(head_part; echo x); top=${top%x}
table=$(boards_part)
end=$'\n\n</details>'
room=$((LIMIT - ${#top} - ${#end}))
if [ ${#table} -gt "$room" ]; then
  # too long: first leave out the Bulgarian table (the app shows those descriptions from ota-manifest.json)
  table=$(NO_BG_TABLE=1 boards_part)
fi
if [ ${#table} -gt "$room" ]; then
  # still too long: cut the table at a whole row
  note=$'\n\n... (cut: the release text is too long, see ota-manifest.json for every board) / (съкратено, вижте ota-manifest.json)'
  keep=$((room - ${#note}))
  [ "$keep" -lt 0 ] && keep=0   # a negative length would cut from the end instead
  table="${table:0:$keep}"
  table="${table%$'\n'*}$note"
fi
printf '%s\n' "$top$table$end"
