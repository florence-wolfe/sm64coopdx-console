#!/usr/bin/env bash
# Builds "sm64coopdx console online.app" in netplay/dist from the release build (cargo build --release -p
# sm64coopdx-console-online first): opened from the Finder, an app bundle runs on its own, where the bare
# program opens in a Terminal window. Signed ad hoc. The command line is still there, inside the bundle:
# "sm64coopdx console online.app/Contents/MacOS/sm64coopdx-console-online" host ...
set -euo pipefail
cd "$(dirname "$0")/.."

version=$(cargo metadata --no-deps --format-version 1 | jq -r '.packages[] | select(.name == "sm64coopdx-console-online") | .version')
app="dist/sm64coopdx console online.app"
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp target/release/sm64coopdx-console-online "$app/Contents/MacOS/sm64coopdx-console-online"
cp packaging/icon.icns "$app/Contents/Resources/icon.icns"
sed "s/__VERSION__/$version/g" packaging/Info.plist > "$app/Contents/Info.plist"
codesign --force --sign - "$app"
codesign --verify --strict "$app"
echo "Built $app (v$version)"
