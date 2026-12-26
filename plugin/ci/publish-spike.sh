#!/usr/bin/env bash
# P2s: adds the MIDI-out SPIKE zip to the release plugin-test-latest under its own name (Verdandi-Companion-Spike-<commit>.zip, .sha256, BUILD-SPIKE.txt). The normal -latest copies, BUILD.txt, the notes and the
# standalone zip are not touched; no -latest copy of the spike is made. Older spike zips beyond the newest KEEP (default 2) are removed.
# inputs: GH_TOKEN, GITHUB_SHA, GITHUB_REPOSITORY, GITHUB_RUN_ID, ZIP_DIR (folder with Verdandi-Companion-Spike-<short>.zip and .sha256), GH
set -eu
GH="${GH:-gh}"
SHA="${GITHUB_SHA:?}"; REPO="${GITHUB_REPOSITORY:?}"; ZIP_DIR="${ZIP_DIR:?}"; KEEP="${KEEP:-2}"
SHORT="$(printf '%s' "$SHA" | cut -c1-7)"
NAME="Verdandi-Companion-Spike-$SHORT.zip"
[ -f "$ZIP_DIR/$NAME" ] || { echo "the zip $NAME is not in $ZIP_DIR"; exit 1; }
TAG=plugin-test-latest
RUN_URL="${GITHUB_SERVER_URL:-https://github.com}/$REPO/actions/runs/${GITHUB_RUN_ID:-0}"
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
cp "$ZIP_DIR/$NAME" "$ZIP_DIR/$NAME.sha256" "$WORK/"
printf 'MIDI-out probe (P2y part C: ccblock; the earlier map and cc modes are still in it): commit %s\nrun %s\nnot a release of the plug-in: an experiment, inert unless the user environment variable VERDANDI_MIDI_SPIKE is ccblock, map, map+live, cc or cc+data\n' "$SHA" "$RUN_URL" > "$WORK/BUILD-SPIKE.txt"
"$GH" release view "$TAG" --repo "$REPO" > /dev/null 2>&1 || { echo "ERROR: the release $TAG does not exist"; exit 1; }
"$GH" release upload "$TAG" "$WORK/$NAME" "$WORK/$NAME.sha256" "$WORK/BUILD-SPIKE.txt" --repo "$REPO" --clobber
"$GH" release view "$TAG" --repo "$REPO" --json assets --jq '.assets | sort_by(.createdAt) | reverse | .[] | .name' \
    | grep -E '^Verdandi-Companion-Spike-[0-9a-f]{7}\.zip$' | tail -n +"$((KEEP + 1))" | while read -r old; do
        echo "removing the old file $old"
        "$GH" release delete-asset "$TAG" "$old" --repo "$REPO" --yes || true
        "$GH" release delete-asset "$TAG" "$old.sha256" --repo "$REPO" --yes 2> /dev/null || true
    done
GOT="$("$GH" release view "$TAG" --repo "$REPO" --json assets --jq '.assets[].name')"
for need in "$NAME" "$NAME.sha256" BUILD-SPIKE.txt; do printf '%s\n' "$GOT" | grep -qx "$need" || { echo "ERROR: the release $TAG is missing $need"; exit 1; }; done
echo "published $TAG: $NAME (sha256 $(cut -d' ' -f1 "$WORK/$NAME.sha256"))"
