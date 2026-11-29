#!/bin/bash
# windows/ci/fetch-tools.sh: the portable tools that scripts and maiden's installer use, fetched for the zip (nothing is installed on the owner's computer, no administrator rights):
#   MinGit        git for Windows' minimal portable zip (git.exe and what it needs), GPL-2.0: for scripts that `git clone` or update their data, submodules included (nb voices)
#   busybox.exe   busybox-w32 (rmyorston), GPL-2.0: sh, cp, cmp, unzip, wget (https), tar, grep, ls, mkdir -p, ... the POSIX tools norns's Lua and scripts run through os.execute (the sidecar uses busybox sh -c
#                 when busybox.exe is next to norns.exe). curl.exe is Windows' own (Windows 10 1803 and later).
# output (OUT, default ./tools-win): busybox.exe, tools/mingit/..., licenses/..., TOOLS.txt (versions and sha256 of what was fetched). environment: GH_TOKEN (the workflow's token: the API rate limit)
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=windows/ci/pin-lib.sh
. "$HERE/pin-lib.sh"
OUT="${OUT:-$PWD/tools-win}"
rm -rf "$OUT"
mkdir -p "$OUT/tools" "$OUT/licenses"
T="$(mktemp -d)"
echo "== MinGit"
# M49: MinGit is the pinned release (windows/ci/pins.env: the URL and the sha256), not "the latest release" of git-for-windows
URL="$MINGIT_URL"
echo "   $URL"
curl -sSfL --retry 3 -o "$T/mingit.zip" "$URL"
pin_sha256 "MinGit zip" "$T/mingit.zip" "$MINGIT_SHA256" || exit 1
mkdir -p "$OUT/tools/mingit"
unzip -q "$T/mingit.zip" -d "$OUT/tools/mingit"
[ -f "$OUT/tools/mingit/cmd/git.exe" ] || { echo "MinGit has no cmd/git.exe"; ls "$OUT/tools/mingit"; exit 1; }
MG_SHA="$(sha256sum "$T/mingit.zip" | cut -d' ' -f1)"
cp "$OUT/tools/mingit/LICENSE.txt" "$OUT/licenses/MinGit-LICENSE.txt" 2> /dev/null || true
echo "== busybox-w32"
ok=0
BB_FROM=""
# M49: busybox.exe is the pinned file (the sha256 in windows/ci/pins.env): a source whose file is another one (a newer busybox-w32) is said and the next source is tried
bb_ok() { # where
    local got
    got="$(sha256sum "$T/busybox.exe" | cut -d' ' -f1)"
    [ "$BUSYBOX_SHA256" = "-" ] && { echo "PIN-LEARN: busybox.exe from $1 sha256 $got"; return 0; }
    [ "$got" = "$BUSYBOX_SHA256" ] && return 0
    echo "PIN MISMATCH: busybox.exe from $1: pinned sha256 $BUSYBOX_SHA256, got $got (not the pinned file: the next source is tried)"
    return 1
}
for f in busybox64u.exe busybox64.exe; do
    if curl -sSfL --retry 3 --retry-delay 5 -o "$T/busybox.exe" "https://frippery.org/files/busybox/$f" && bb_ok "https://frippery.org/files/busybox/$f"; then echo "   $f"; BB_NAME="$f"; BB_FROM="https://frippery.org/files/busybox/$f"; ok=1; break; fi
done
# the home page of busybox-w32 refused the runner (HTTP 403) on 2026-11-13 although it answered earlier the same day: the next sources, in this order, are the release assets of the project on GitHub, then the busybox.exe of the
# newest release of this program (it was fetched from the first source then; the zip is only unpacked for that one file, and TOOLS.txt says where this copy came from)
if [ "$ok" != 1 ]; then
    echo "   frippery.org did not answer: trying the GitHub releases of busybox-w32"
    # every busybox64u.exe / busybox64.exe of the last 10 releases, newest first: the one that is the pinned file is taken (an older release has it when the newest does not)
    BB_URLS="$(curl -sSf ${GH_TOKEN:+-H "Authorization: Bearer $GH_TOKEN"} "https://api.github.com/repos/rmyorston/busybox-w32/releases?per_page=10" 2> /dev/null | python3 -c '
import json,sys
try:
    rel = json.load(sys.stdin)
except Exception:
    rel = []
for r in rel:
    for a in r.get("assets", []):
        if a["name"] in ("busybox64u.exe", "busybox64.exe"):
            print(a["browser_download_url"])
' 2> /dev/null)"
    for BB_URL in $BB_URLS; do
        if curl -sSfL --retry 3 -o "$T/busybox.exe" "$BB_URL" && bb_ok "$BB_URL"; then BB_NAME="$(basename "$BB_URL")"; BB_FROM="$BB_URL"; ok=1; echo "   $BB_URL"; break; fi
    done
fi
if [ "$ok" != 1 ] && [ -n "${GITHUB_REPOSITORY:-}" ]; then
    echo "   trying the busybox.exe of the newest release of this program"
    REL_URL="https://github.com/$GITHUB_REPOSITORY/releases/download/windows-latest/Verdandi-windows-latest.zip"
    if curl -sSfL --retry 3 -o "$T/prev.zip" "$REL_URL" && unzip -q -o -j "$T/prev.zip" "*/busybox.exe" -d "$T/prev" 2> /dev/null || unzip -q -o -j "$T/prev.zip" "busybox.exe" -d "$T/prev" 2> /dev/null; then
        if [ -f "$T/prev/busybox.exe" ]; then cp "$T/prev/busybox.exe" "$T/busybox.exe"; if bb_ok "the previous release of this program"; then BB_NAME="busybox.exe"; BB_FROM="the previous release of this program ($REL_URL)"; ok=1; echo "   $BB_FROM"; fi; fi
    fi
fi
[ "$ok" = 1 ] || { echo "busybox-w32 could not be fetched (frippery.org, GitHub releases, the previous release)"; exit 1; }
[ "$(head -c 2 "$T/busybox.exe")" = "MZ" ] || { echo "the busybox download is not a Windows program"; exit 1; }
cp "$T/busybox.exe" "$OUT/busybox.exe"
BB_SHA="$(sha256sum "$T/busybox.exe" | cut -d' ' -f1)"
{
    echo "MinGit: $URL"
    echo "  sha256 $MG_SHA"
    echo "busybox-w32: $BB_FROM, file $BB_NAME (source: https://github.com/rmyorston/busybox-w32, GPL-2.0)"
    echo "  sha256 $BB_SHA"
    echo "fetched: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} > "$OUT/TOOLS.txt"
cat "$OUT/TOOLS.txt"
echo "tools: done, $OUT"
