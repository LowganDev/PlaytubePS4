#!/usr/bin/env bash
# Downloads for a screenshot script: tests/ui/<script>.downloads is the list (one download a line), copied to
# <data>/downloads with, for each, an empty file of its size (nothing is downloaded) and a picture from the fake.
# Usage: seed_downloads.sh <list> <data-dir> <fake-url> <ca-file>
set -euo pipefail
list=$1 data=$2 url=$3 ca=$4
folder=$data/downloads
mkdir -p "$folder"
cp "$list" "$folder/downloads.json"
grep -o '"id":"[^"]*".*' "$list" | while IFS= read -r line; do
    id=$(printf '%s' "$line" | sed 's/^"id":"\([^"]*\)".*/\1/')
    state=$(printf '%s' "$line" | sed 's/.*"state":"\([^"]*\)".*/\1/')
    total=$(printf '%s' "$line" | sed 's/.*"total":\([0-9]*\).*/\1/')
    mkdir -p "$folder/$id"
    if [ "$state" = done ]; then
        truncate -s "$total" "$folder/$id/video.mp4"
    else
        truncate -s $((total * 42 / 100)) "$folder/$id/video.mp4.part"
    fi
    curl -sf --cacert "$ca" -o "$folder/$id/thumb.jpg" "$url/img/vi/$id/hq720.jpg"
done
