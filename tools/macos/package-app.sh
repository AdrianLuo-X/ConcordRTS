#!/bin/sh
# Builds a self-contained "Yuri's Revenge.app" (and a zip) for private use from:
#   - a concord_runtime build (arm64, macOS 12+, SDL3 linked statically)
#   - a data directory produced by prepare-data.sh from the user's own game
#
# The result contains original game data: do not redistribute it.
#
# usage: package-app.sh <concord_runtime> <data dir> <output dir>
set -eu

BINARY=$1
GAME="$2/RedAlert2/GameMD"
EXPORTS="$2/local_data/resources/mix_exports"
OUT=$3
HERE=$(cd "$(dirname "$0")" && pwd)

APP="$OUT/Yuri's Revenge.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources/RedAlert2/GameMD" \
         "$APP/Contents/Resources/local_data/resources"

cp "$BINARY" "$APP/Contents/MacOS/concord_runtime"
cp "$HERE/launcher.sh" "$APP/Contents/MacOS/YurisRevenge"
chmod +x "$APP/Contents/MacOS/YurisRevenge" "$APP/Contents/MacOS/concord_runtime"
cp "$HERE/Info.plist" "$APP/Contents/Info.plist"

# Original game data (real files, no links). Bink movies are not playable on
# macOS, so the movie archives are left out.
for f in "$GAME"/*; do
    name=$(basename "$f")
    case "$(echo "$name" | tr 'A-Z' 'a-z')" in
        movies0*.mix|movmd0*.mix) continue ;;
    esac
    [ -f "$f" ] || continue
    cp -L "$f" "$APP/Contents/Resources/RedAlert2/GameMD/$name"
done
ln -s GameMD "$APP/Contents/Resources/RedAlert2/Game"

# Prepared archive exports (read-only at run time).
rsync -a --copy-unsafe-links "$EXPORTS/" "$APP/Contents/Resources/local_data/resources/mix_exports/"

# Icon from the game's own launcher art, if present.
ICONSRC=""
for candidate in "$GAME/launchermd.bmp" "$GAME/launcher.bmp"; do
    [ -f "$candidate" ] && { ICONSRC=$candidate; break; }
done
if [ -n "$ICONSRC" ]; then
    TMP=$(mktemp -d)
    mkdir "$TMP/AppIcon.iconset"
    sips -s format png "$ICONSRC" --out "$TMP/base.png" >/dev/null
    for s in 16 32 128 256 512; do
        sips -z $s $s "$TMP/base.png" --out "$TMP/AppIcon.iconset/icon_${s}x${s}.png" >/dev/null
        d=$((s * 2))
        sips -z $d $d "$TMP/base.png" --out "$TMP/AppIcon.iconset/icon_${s}x${s}@2x.png" >/dev/null
    done
    iconutil -c icns "$TMP/AppIcon.iconset" -o "$APP/Contents/Resources/AppIcon.icns" || true
    rm -rf "$TMP"
fi

# Ad-hoc signature so Apple silicon will execute the bundle.
codesign --force --deep --sign - "$APP"

cp "$HERE/README-player.txt" "$OUT/使用说明.txt"
(cd "$OUT" && rm -f "YurisRevenge-macOS.zip" && ditto -c -k --keepParent "Yuri's Revenge.app" "YurisRevenge-macOS.zip" \
    && zip -q "YurisRevenge-macOS.zip" "使用说明.txt")
echo "App: $APP"
echo "Zip: $OUT/YurisRevenge-macOS.zip"
