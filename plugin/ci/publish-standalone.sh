#!/usr/bin/env bash
# Adds the STANDALONE zip of a green run of the plug-in branch to the release plugin-test-latest (the plug-in project's own release; windows-latest, the per-commit windows-* releases, the Linux package and every tag stay as they are).
# Why: the standalone built by this branch carries the P2g changes (the MIDI MAP preset "push 2", the row SAVE AS PUSH 2, the device rows, ARC KEY in built-in presets). The workflow windows-m1 only publishes on linux-port, and the plug-in branch must
# never write there, so the zip it built (the artifact m1-zip of the same run) is put on the plug-in release under its own name.
# inputs: GH_TOKEN, GITHUB_SHA, GITHUB_REPOSITORY, GITHUB_RUN_ID, ZIP (the file Verdandi-windows-latest.zip of the artifact m1-zip), KEEP (standalone zips to keep, default 2), GH (default gh)
# The file is checked first: it must hold this branch's lua/core/midimap_settings.lua with the P2g text (push2_own_allowed) and a BUILD.txt. If not, nothing is uploaded and the step fails with the reason.
set -eu
GH="${GH:-gh}"
SHA="${GITHUB_SHA:?}"; REPO="${GITHUB_REPOSITORY:?}"; ZIP="${ZIP:?}"; KEEP="${KEEP:-2}"
SHORT="$(printf '%s' "$SHA" | cut -c1-7)"
TAG=plugin-test-latest
[ -f "$ZIP" ] || { echo "the standalone zip is not there: $ZIP"; exit 1; }
LUA="$(unzip -Z1 "$ZIP" | grep -E '(^|/)lua/core/midimap_settings\.lua$' | head -n 1 || true)"
[ -n "$LUA" ] || { echo "ERROR: $ZIP has no lua/core/midimap_settings.lua"; exit 1; }
unzip -p "$ZIP" "$LUA" | grep -q 'push2_own_allowed' || { echo "ERROR: the midimap_settings.lua in $ZIP does not have the P2g changes (push2_own_allowed)"; exit 1; }
BT="$(unzip -Z1 "$ZIP" | grep -E '(^|/)BUILD\.txt$' | head -n 1 || true)"
[ -n "$BT" ] || { echo "ERROR: $ZIP has no BUILD.txt"; exit 1; }
echo "standalone zip: $(unzip -p "$ZIP" "$BT" | head -n 1) (folder inside: ${BT%%/*})"
NAME="Verdandi-Standalone-P2g-$SHORT.zip"
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
cp "$ZIP" "$WORK/$NAME"
HASH="$(sha256sum "$WORK/$NAME" | cut -d' ' -f1)"
printf '%s  %s\n' "$HASH" "$NAME" > "$WORK/$NAME.sha256"
"$GH" release view "$TAG" --repo "$REPO" > /dev/null 2>&1 || { echo "ERROR: the release $TAG does not exist (the plug-in zip is published first)"; exit 1; }
"$GH" release upload "$TAG" "$WORK/$NAME" "$WORK/$NAME.sha256" --repo "$REPO" --clobber
# only older standalone zips of THIS kind are removed (beyond the newest KEEP, newest by upload time)
"$GH" release view "$TAG" --repo "$REPO" --json assets --jq '.assets | sort_by(.createdAt) | reverse | .[] | .name' \
    | grep -E '^Verdandi-Standalone-P2g-[0-9a-f]{7}\.zip$' | tail -n +"$((KEEP + 1))" | while read -r old; do
        echo "removing the old file $old"
        "$GH" release delete-asset "$TAG" "$old" --repo "$REPO" --yes || true
        "$GH" release delete-asset "$TAG" "$old.sha256" --repo "$REPO" --yes 2> /dev/null || true
    done
GOT="$("$GH" release view "$TAG" --repo "$REPO" --json assets --jq '.assets[].name')"
for need in "$NAME" "$NAME.sha256"; do printf '%s\n' "$GOT" | grep -qx "$need" || { echo "ERROR: the release $TAG is missing $need"; exit 1; }; done
echo "published $TAG: $NAME (sha256 $HASH)"
