#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 shadPS4 Emulator Project
# SPDX-License-Identifier: GPL-2.0-or-later
# Puts one Windows build on the branch "windows-latest-build", where the Godzilla Mod Hub finds it without a login.
# The branch only ever holds the newest build. Usage: publish_windows.sh <package folder> <full commit> <branch> <remote>
set -euo pipefail
pkg=$(realpath "$1"); rev=$2; from=$3; remote=$4
short=${rev:0:7}; name="shadPS4-win64-$short.zip"
[ -s "$pkg/shadPS4.exe" ] || { echo "no shadPS4.exe in the package"; exit 1; }
work=$(mktemp -d); cd "$work"
(cd "$pkg" && zip -q -9 -r "$work/$name" .)
size=$(stat -c %s "$name")
[ "$size" -lt 99000000 ] || { echo "$size bytes is more than GitHub takes in one file"; exit 1; }
sum=$(sha256sum "$name" | cut -d' ' -f1)
cat > build.json <<J
{"rev": "$rev", "branch": "$from", "file": "$name", "size": $size, "sha256": "$sum", "date": "$(date -u +%Y-%m-%d)"}
J
cat > README.md <<J
# Newest Windows build of $from

[$name]($name), built from [$short](https://github.com/${GITHUB_REPOSITORY:-dattard98-beep/shadPS4}/tree/$rev). A fork of shadPS4, GPL-2.0; the source is at that link.
This branch is written by the build and always holds only the newest one. The Godzilla Mod Hub reads build.json.
J
git init -q -b windows-latest-build
git config user.name "github-actions[bot]"
git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
git add . && git commit -q -m "Windows build $short"
git push -q --force "$remote" windows-latest-build
echo "published $name ($size bytes)"
