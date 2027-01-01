#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Downloads what the map is made of into a work folder: Overture Maps (OpenStreetMap roads, land, places) and SRTM heights.
#   ./fetch.sh work-folder [release]
set -e
W=${1:?work folder}; R=${2:-2026-12-16.0}
mkdir -p "$W/raw" "$W/hgt"
for t in seg "bg div infra land" "water use cover" "place build"; do env -u AWS_ACCESS_KEY_ID -u AWS_SECRET_ACCESS_KEY -u AWS_SESSION_TOKEN python3 "$(dirname "$0")/fetch.py" "$W/raw" "$R" $t & done
for la in 41 42 43 44; do for lo in 22 23 24 25 26 27 28; do echo N${la}/N${la}E0${lo}.hgt.gz; done; done |
  xargs -P 6 -I{} sh -c 'f="$1/hgt/$(basename $2)"; [ -s "$f" ] || curl -sf -o "$f" "https://elevation-tiles-prod.s3.amazonaws.com/skadi/$2"' _ "$W" {}
wait
