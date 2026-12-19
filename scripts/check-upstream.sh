#!/bin/sh
# Lookout: HQ for Hermes agents, as a native Omarchy app.
# Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#
# Lists what changed in hermes-hq-app since the native revision docs/upstream.md says Lookout follows.
# Usage: scripts/check-upstream.sh <path to a clone of hermes-hq-app>
set -eu
clone=${1:?usage: scripts/check-upstream.sh <path to a clone of hermes-hq-app>}
here=$(dirname "$0")/..
base=$(grep -o '`[0-9a-f]\{40\}`' "$here/docs/upstream.md" | head -1 | tr -d '`')
git -C "$clone" fetch --quiet origin
head=$(git -C "$clone" rev-parse origin/HEAD)
echo "Following $base; upstream is at $head."
echo
echo "Native HQ since then:"
git -C "$clone" log --format='  %h %cs %s' "$base..$head" -- . ':!v2' || true
echo
echo "HQ 2 (v2/) since then:"
git -C "$clone" log --format='  %h %cs %s' "$base..$head" -- v2 || true
