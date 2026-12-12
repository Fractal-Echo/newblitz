#!/bin/bash
# The tester editions of a release (docs/TESTERS.md): the same commit built with TESTER=1 for Mac, Windows and Android,
# packaged into build/release/<version>-tester<N>/ and scanned. make_release.sh runs this after the release itself
# (RELEASE_NO_TESTER=1 skips); it rebuilds the Mac, Windows and Android build folders, so it must come after the
# release's own packaging. Nothing is uploaded or published.
#
#   tools/release/make_tester.sh <version> [tester number, default 1]
#   RELEASE_SKIP_BUILD=1   package what's built already
#   RELEASE_NO_ANDROID=1   leave the APK out
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
V=${1:?version}; T=tester${2:-1}
OUT=build/release/$V-$T
STAGE=build/tester/stage
LOGS=build/release/logs
mkdir -p "$LOGS"
say() { printf '\n== %s\n' "$*"; }

if [ -z "${RELEASE_NO_ANDROID:-}" ]; then
    if [ -z "${BLITZ_ANDROID_KEYSTORE:-}" ] && [ -f "$HOME/Keys/newblitz-release.jks" ]; then
        export BLITZ_ANDROID_KEYSTORE="$HOME/Keys/newblitz-release.jks" BLITZ_ANDROID_KEYSTORE_ALIAS="${BLITZ_ANDROID_KEYSTORE_ALIAS:-newblitz}"
    fi
    if [ -z "${BLITZ_ANDROID_KEYSTORE_PASS:-}" ]; then
        BLITZ_ANDROID_KEYSTORE_PASS=$(security find-generic-password -a newblitz -s newblitz-release-keystore -w 2>/dev/null) \
            && export BLITZ_ANDROID_KEYSTORE_PASS || true
    fi
    [ -n "${BLITZ_ANDROID_KEYSTORE:-}" ] && [ -n "${BLITZ_ANDROID_KEYSTORE_PASS:-}" ] || {
        echo "no Android release key for the tester APK (see make_release.sh), or RELEASE_NO_ANDROID=1"; exit 1; }
fi

if [ -z "${RELEASE_SKIP_BUILD:-}" ]; then
    say "tester build (log: $LOGS/tester_build.log)"
    TARGETS="app-modern win-modern"; [ -n "${RELEASE_NO_ANDROID:-}" ] || TARGETS="$TARGETS android-modern"
    if ! make BLITZ_CONTENT=public RELEASE=1 VERSION="$V" TESTER=1 $TARGETS > "$LOGS/tester_build.log" 2>&1; then
        grep -E "error:|Error [0-9]|\*\*\*" "$LOGS/tester_build.log" | head -20
        echo "tester build failed: $LOGS/tester_build.log"; exit 1
    fi
fi

rm -rf "$OUT" "$STAGE"; mkdir -p "$OUT" "$STAGE/mac" "$STAGE/windows"
say "tester Mac"
ditto --norsrc --noextattr --noqtn build/app_modern_public/BlitzRecompiled.app "$STAGE/mac/New Blitz.app"
rm -f "$STAGE/mac/New Blitz.app/Contents/Resources/devices/content.txt"
chmod -R u+rwX,go+rX "$STAGE/mac/New Blitz.app"
grep -q "<string>$V</string>" "$STAGE/mac/New Blitz.app/Contents/Info.plist" || { echo "the Mac app isn't version $V"; exit 1; }
codesign --options=runtime --sign - --entitlements platform/macos/entitlements_dist.plist --deep --force "$STAGE/mac/New Blitz.app"
codesign --verify --deep --strict "$STAGE/mac/New Blitz.app"
(cd "$STAGE/mac" && ditto -c -k --norsrc --noextattr --noqtn . "$ROOT/$OUT/NewBlitz-v$V-$T-macOS-arm64.zip")

say "tester Windows"
W=build/win_modern; d="$STAGE/windows/New Blitz"; mkdir -p "$d"
cp "$W/New Blitz.exe" "$W"/*.dll "$d/"
for f in recompcontrollerdb.txt icon.png; do [ -f "$W/$f" ] && cp "$W/$f" "$d/"; done
for f in assets packs art paks sync; do [ -d "$W/$f" ] && cp -R "$W/$f" "$d/"; done
rm -rf "$d/packs/blitz2026" "$d/packs/pac12" "$d/houston" "$d/uniforms" "$d/announcer" "$d/probowl" "$d/rosters" "$d/art/vs_right"
chmod -R u+rwX,go+rX "$d"
(cd "$STAGE/windows" && zip -qry -X "$ROOT/$OUT/NewBlitz-v$V-$T-Windows-x64.zip" "New Blitz")
# the .pdb names this machine's folders: kept beside the downloads, never uploaded or scanned
mkdir -p "$OUT/windows-symbols" && cp -p "$W/New Blitz.exe" "$W/New Blitz.pdb" "$OUT/windows-symbols/"

if [ -z "${RELEASE_NO_ANDROID:-}" ]; then
    say "tester Android"
    cp build/android/app_modern/NewBlitz.apk "$OUT/NewBlitz-v$V-$T-Android.apk"
fi
(cd "$OUT" && shasum -a 256 NewBlitz-* > SHA256SUMS)

say "tester scan"
tools/release_scan.sh "$OUT"/NewBlitz-*
say "done: $OUT"
cat "$OUT/SHA256SUMS"
