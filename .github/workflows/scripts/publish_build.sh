#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 shadPS4 Emulator Project
# SPDX-License-Identifier: GPL-2.0-or-later
# Puts one finished build on the branch "<system>-latest-build", where the Godzilla Mod Hub finds it without a login
# (a build of net-latency-beta on "<system>-beta-build", for testing).
# The branch only ever holds the newest build. Usage: publish_build.sh <windows|linux|mac> <package folder> <full commit> <branch> <remote>
set -euo pipefail
case "$1" in
  windows) title=Windows; label=win64; main=shadPS4.exe ;;
  linux) title=Linux; label=linux; main=Shadps4-sdl.AppImage ;;
  mac) title=Mac; label=macos; main=shadps4 ;;
  *) echo "unknown system $1"; exit 1 ;;
esac
to="$1-latest-build"
# Builds of the beta branch go to "<system>-beta-build", where the Mod Hub does not look.
[ "$4" != net-latency-beta ] || to="$1-beta-build"
pkg=$(realpath "$2"); rev=$3; from=$4; remote=$5
short=${rev:0:7}; name="shadPS4-$label-$short.zip"
[ -s "$pkg/$main" ] || { echo "no $main in the package"; exit 1; }
[ "$1" = windows ] || chmod +x "$pkg/$main"
work=$(mktemp -d); cd "$work"
(cd "$pkg" && zip -q -9 -r "$work/$name" .)
size=$(stat -c %s "$name")
[ "$size" -lt 99000000 ] || { echo "$size bytes is more than GitHub takes in one file"; exit 1; }
sum=$(sha256sum "$name" | cut -d' ' -f1)
cat > build.json <<J
{"rev": "$rev", "branch": "$from", "file": "$name", "size": $size, "sha256": "$sum", "date": "$(date -u +%Y-%m-%d)"}
J
cat > README.md <<J
# Newest $title build of $from

[$name]($name), built from [$short](https://github.com/${GITHUB_REPOSITORY:-dattard98-beep/shadPS4}/tree/$rev). A fork of shadPS4, GPL-2.0; the source is at that link.
This branch is written by the build and always holds only the newest one. The Godzilla Mod Hub reads build.json of the "latest-build" branches only.
J
git init -q -b "$to"
git config user.name "github-actions[bot]"
git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
git add . && git commit -q -m "$title build $short"
git push -q --force "$remote" "$to"
echo "published $name ($size bytes)"
