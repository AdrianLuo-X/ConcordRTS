#!/bin/sh
# Bundle entry point. Game data inside the .app is read-only; everything the
# game writes (settings, campaign progress, caches, saves) goes to the user's
# Application Support folder.
CONTENTS=$(cd "$(dirname "$0")/.." && pwd)
RES="$CONTENTS/Resources"
DATA="$HOME/Library/Application Support/ConcordRTS-YR"
LOCAL="$DATA/local_data"
mkdir -p "$LOCAL"

# The bundle may move (or be translocated by Gatekeeper); refresh the link to
# the read-only exports on every launch.
if [ -L "$LOCAL/resources" ] || [ ! -e "$LOCAL/resources" ]; then
    ln -sfn "$RES/local_data/resources" "$LOCAL/resources"
fi

cd "$DATA" || exit 1
exec "$CONTENTS/MacOS/concord_runtime" \
    --config "$LOCAL/runtime_config.ini" \
    --resource-root "$RES/RedAlert2" \
    --local-data-root "$LOCAL" \
    "$@" >>"$DATA/last-run.log" 2>&1
