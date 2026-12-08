#!/bin/sh
# Prepares a private data directory for the macOS runtime from the user's own
# RA2/YR installation:
#
#   <data dir>/RedAlert2/GameMD/        links to the original game files + game.fnt
#   <data dir>/RedAlert2/Game -> GameMD
#   <data dir>/local_data/resources/mix_exports/
#
# Names are harvested twice: the second pass also reads the INI files the
# first pass exported, which name most art and audio entries.
#
# usage: prepare-data.sh <YR install dir> <data dir>
set -eu

GAME=$(cd "$1" && pwd)
DATA=$2
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
EXPORTS="$DATA/local_data/resources/mix_exports"
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

clang++ -std=c++20 -O2 -I "$ROOT/src" -o "$WORK/MixExport" "$ROOT/tools/macos/MixExport.cpp" \
    "$ROOT/src/assets/archive/MixArchive.cpp" "$ROOT/src/assets/archive/WestwoodCrypto.cpp"

# Bink movie archives are not used on macOS.
ARCHIVES=$(find "$GAME" -maxdepth 1 -type f -iname '*.mix' \
    ! -iname 'movies0*.mix' ! -iname 'movmd0*.mix' | sort)

mkdir -p "$EXPORTS"
python3 "$ROOT/tools/macos/harvest-names.py" "$ROOT/src" "$WORK/names.txt" "$GAME"
echo "$ARCHIVES" | tr '\n' '\0' | xargs -0 "$WORK/MixExport" "$EXPORTS" "$WORK/names.txt"
python3 "$ROOT/tools/macos/harvest-names.py" "$ROOT/src" "$WORK/names.txt" "$GAME" "$EXPORTS"
echo "$ARCHIVES" | tr '\n' '\0' | xargs -0 "$WORK/MixExport" "$EXPORTS" "$WORK/names.txt"
ln -sfn language "$EXPORTS/lang"

mkdir -p "$DATA/RedAlert2/GameMD"
for file in "$GAME"/*; do
    [ -f "$file" ] && ln -sf "$file" "$DATA/RedAlert2/GameMD/$(basename "$file")"
done
cp "$EXPORTS/ra2/local/game.fnt" "$DATA/RedAlert2/GameMD/game.fnt"
ln -sfn GameMD "$DATA/RedAlert2/Game"
echo "Data: $DATA"
