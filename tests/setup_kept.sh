#!/usr/bin/env bash
# A new install closed in the middle of its first-launch setup shows the setup again at the next start, even though
# its first start left an account file behind (signed out). Usage: setup_kept.sh <playtube> <empty data dir>
set -eu
app="$1"; dir="$2"
rm -rf "$dir"; mkdir -p "$dir"
"$app" --hidden --frames 5 --data-dir "$dir" >/dev/null 2>&1
grep -q '"setupDone":false' "$dir/settings.json" || { echo "first start: the setup is not pending"; exit 1; }
# what the console's first start leaves beside it (on Linux the one profile's files are in the data folder)
printf '{"imported":true}' > "$dir/account.json"
"$app" --hidden --frames 5 --data-dir "$dir" >/dev/null 2>&1
grep -q '"setupDone":false' "$dir/settings.json" || { echo "second start: the setup was passed by itself"; exit 1; }
# an install from before the setup: a sign-in, no settings file
rm -f "$dir/settings.json"
"$app" --hidden --frames 5 --data-dir "$dir" >/dev/null 2>&1
grep -q '"setupDone":true' "$dir/settings.json" || { echo "older install: shown the setup"; exit 1; }
echo ok
