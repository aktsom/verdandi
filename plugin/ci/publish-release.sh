#!/usr/bin/env bash
# Publishes the zip of a green run to the release plugin-test-latest (its own release, nothing else of the project is touched).
# inputs: GH_TOKEN (the workflow token, contents: write), GITHUB_SHA, GITHUB_REPOSITORY, GITHUB_RUN_ID, ZIP_DIR (folder with Verdandi-Companion-Test-<short>.zip and .sha256), BASE_SHA (a commit without workflow changes: see below)
# The release has a fixed address; the files carry the commit in their names. The release is created once and then updated in place: new files go on first, only
# older versioned zips of THIS plug-in (beyond the newest KEEP) are removed, nothing else.
# The tag: GitHub does not let the workflow token create a tag at a commit that changes a workflow file, so the release is created with its tag on BASE_SHA
# (the commit the plug-in project started from); the commit of the build is in the file names, BUILD.txt and the notes. The tag is moved to the build commit when GitHub allows it.
set -eu
GH="${GH:-gh}"
SHA="${GITHUB_SHA:?}"; REPO="${GITHUB_REPOSITORY:?}"; ZIP_DIR="${ZIP_DIR:?}"; BASE_SHA="${BASE_SHA:?}"
KEEP="${KEEP:-3}"
SHORT="$(printf '%s' "$SHA" | cut -c1-7)"
NAME="Verdandi-Companion-Test-$SHORT.zip"
[ -f "$ZIP_DIR/$NAME" ] || { echo "the zip $NAME is not in $ZIP_DIR"; exit 1; }
RUN_URL="${GITHUB_SERVER_URL:-https://github.com}/$REPO/actions/runs/${GITHUB_RUN_ID:-0}"
TAG=plugin-test-latest
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
cp "$ZIP_DIR/$NAME" "$ZIP_DIR/$NAME.sha256" "$WORK/"
cp "$ZIP_DIR/$NAME" "$WORK/Verdandi-Companion-Test-latest.zip"
printf '%s  Verdandi-Companion-Test-latest.zip\n' "$(cut -d' ' -f1 "$ZIP_DIR/$NAME.sha256")" > "$WORK/Verdandi-Companion-Test-latest.zip.sha256"
printf 'commit %s\nrun %s\n' "$SHA" "$RUN_URL" > "$WORK/BUILD.txt"
cat > "$WORK/notes.md" <<EON
**Verdandi Companion Test, stage P1** (a VST3 instrument for Ableton Live on Windows: Verdandi runs inside it; the six mono / three stereo extra outputs stay silent until stage P2). Build of commit \`$SHORT\` ([run]($RUN_URL)).

Download \`$NAME\` (the same file as \`Verdandi-Companion-Test-latest.zip\`), unzip it, run \`install.cmd\`. README.txt is inside the zip. This is a separate project from the Verdandi standalone: it has its own release and does not touch \`windows-latest\` or the Linux package.

The release also holds \`Verdandi-Standalone-P2g-<commit>.zip\`: the Windows STANDALONE built from the same commit (0.10.22 with the P2g changes of the MIDI MAP preset push 2). It unpacks to a folder named \`Verdandi\`: unpack it into a NEW empty folder, never over your 0.10.22 folder, and do not run its update-and-run.cmd (that fetches windows-latest).
The commit of the build is in the file name and in BUILD.txt (the tag of this release stays on the commit the plug-in project started from).
EON
ASSETS=("$WORK/$NAME" "$WORK/$NAME.sha256" "$WORK/Verdandi-Companion-Test-latest.zip" "$WORK/Verdandi-Companion-Test-latest.zip.sha256" "$WORK/BUILD.txt")
if "$GH" release view "$TAG" --repo "$REPO" > /dev/null 2>&1; then
    "$GH" release upload "$TAG" "${ASSETS[@]}" --repo "$REPO" --clobber
    "$GH" api -X PATCH "repos/$REPO/git/refs/tags/$TAG" -f sha="$SHA" -F force=true > /dev/null 2>&1 \
        && echo "tag moved to $SHORT" || echo "tag stays where it is (GitHub did not allow moving it); the files are this build"
    "$GH" release edit "$TAG" --repo "$REPO" --title "Verdandi Companion Test (P1): newest build $SHORT" --notes-file "$WORK/notes.md" --prerelease
else
    "$GH" release create "$TAG" "${ASSETS[@]}" --repo "$REPO" --target "$BASE_SHA" --title "Verdandi Companion Test (P1): newest build $SHORT" --notes-file "$WORK/notes.md" --prerelease
    "$GH" api -X PATCH "repos/$REPO/git/refs/tags/$TAG" -f sha="$SHA" -F force=true > /dev/null 2>&1 \
        && echo "tag moved to $SHORT" || echo "tag stays on the base commit (GitHub did not allow moving it); the files are this build"
fi
# only older versioned zips of this plug-in are removed (beyond the newest KEEP, newest by upload time)
"$GH" release view "$TAG" --repo "$REPO" --json assets --jq '.assets | sort_by(.createdAt) | reverse | .[] | .name' \
    | grep -E '^Verdandi-Companion-Test-[0-9a-f]{7}\.zip$' | tail -n +"$((KEEP + 1))" | while read -r old; do
        echo "removing the old file $old"
        "$GH" release delete-asset "$TAG" "$old" --repo "$REPO" --yes || true
        "$GH" release delete-asset "$TAG" "$old.sha256" --repo "$REPO" --yes 2> /dev/null || true
    done
GOT="$("$GH" release view "$TAG" --repo "$REPO" --json assets --jq '.assets[].name')"
missing=""
for need in "$NAME" "$NAME.sha256" Verdandi-Companion-Test-latest.zip Verdandi-Companion-Test-latest.zip.sha256 BUILD.txt; do
    printf '%s\n' "$GOT" | grep -qx "$need" || missing="$missing $need"
done
[ -z "$missing" ] || { echo "ERROR: the release $TAG is missing:$missing"; exit 1; }
echo "published $TAG: $NAME"
