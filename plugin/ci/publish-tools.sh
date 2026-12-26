#!/usr/bin/env bash
# P2z: adds the timing tools zip to the release plugin-test-latest under its own name (Verdandi-Timing-Tools-<commit>.zip + .sha256). Nothing else in the release is touched; no -latest copy is made.
# The zip holds plugin/tools/timing (the analysis tool, the two norns test scripts, README). Older tools zips beyond the newest KEEP (default 2) are removed.
# inputs: GH_TOKEN, GITHUB_SHA, GITHUB_REPOSITORY, run from the repository root (a checkout), GH
set -eu
GH="${GH:-gh}"
SHA="${GITHUB_SHA:?}"; REPO="${GITHUB_REPOSITORY:?}"; KEEP="${KEEP:-2}"
SHORT="$(printf '%s' "$SHA" | cut -c1-7)"
NAME="Verdandi-Timing-Tools-$SHORT.zip"
TAG=plugin-test-latest
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/Verdandi-Timing-Tools"
cp -r plugin/tools/timing/. "$WORK/Verdandi-Timing-Tools/"
find "$WORK" -name __pycache__ -prune -exec rm -rf {} +
(cd "$WORK" && zip -qr "$NAME" Verdandi-Timing-Tools && sha256sum "$NAME" > "$NAME.sha256")
"$GH" release view "$TAG" --repo "$REPO" > /dev/null 2>&1 || { echo "ERROR: the release $TAG does not exist"; exit 1; }
"$GH" release upload "$TAG" "$WORK/$NAME" "$WORK/$NAME.sha256" --repo "$REPO" --clobber
"$GH" release view "$TAG" --repo "$REPO" --json assets --jq '.assets | sort_by(.createdAt) | reverse | .[] | .name' \
    | grep -E '^Verdandi-Timing-Tools-[0-9a-f]{7}\.zip$' | tail -n +"$((KEEP + 1))" | while read -r old; do
        echo "removing the old file $old"
        "$GH" release delete-asset "$TAG" "$old" --repo "$REPO" --yes || true
        "$GH" release delete-asset "$TAG" "$old.sha256" --repo "$REPO" --yes 2> /dev/null || true
    done
echo "published $TAG: $NAME (sha256 $(cut -d' ' -f1 "$WORK/$NAME.sha256"))"
