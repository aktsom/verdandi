#!/usr/bin/env bash
# windows/twins/ci/stage.sh <outdir>: puts the pieces of the twins engine recipe into <outdir>\twins (the folder that ships in the zip, next to norns.exe):
#   twins-engine.exe (built here, static), twins-build.ps1, twins-packages.lock (the lock lines of the set "twins"), zstd.exe + libzstd.dll (from the pinned package), sc-headers (SuperCollider plugin headers of the pinned
#   tag: GPL-3.0, a few hundred KB), licences. NOTHING compiled from twins goes in here: the engine of the script is built on the owner's PC.
# run in the MSYS2 UCRT64 shell after `windows/ci/msys2-pin.sh install twins`.
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
OUT="${1:?usage: stage.sh <outdir>}/twins"
# shellcheck source=windows/ci/pins.env
. "$REPO/windows/ci/pins.env"
SC_TAG="${SC_TAG:-Version-3.14.1}"
mkdir -p "$OUT/sc-headers" "$OUT/licenses"
gcc -O2 -Wall -static -o "$OUT/twins-engine.exe" "$REPO/windows/twins/twins-engine.c"
cp "$REPO/windows/twins/twins-build.ps1" "$OUT/"
grep -E '^ucrt64 .*[ ,]twins$' "$REPO/windows/ci/msys2-packages.lock" > "$OUT/twins-packages.lock"
[ "$(wc -l < "$OUT/twins-packages.lock")" -ge 15 ] || { echo "the lock has no set twins"; exit 1; }
B="$(cygpath -u "${MINGW_PREFIX:-/ucrt64}" 2> /dev/null || echo /ucrt64)/bin"
cp "$B/zstd.exe" "$B/libzstd.dll" "$OUT/"
# the SuperCollider headers of the pinned tag (the same commit as the SuperCollider of the standalone: windows/ci/pins.env)
SCSRC="$(mktemp -d)"
git clone -q --depth 1 --branch "$SC_TAG" https://github.com/supercollider/supercollider.git "$SCSRC/sc"
got="$(git -C "$SCSRC/sc" rev-parse HEAD)"
[ "$got" = "$SC_COMMIT" ] || { echo "SuperCollider $SC_TAG is $got, the pin says $SC_COMMIT"; exit 1; }
cp -r "$SCSRC/sc/include/plugin_interface" "$SCSRC/sc/include/common" "$OUT/sc-headers/"
cp "$SCSRC/sc/COPYING" "$OUT/licenses/SuperCollider-COPYING.txt"
rm -rf "$SCSRC"
cat > "$OUT/licenses/README.txt" <<'TXT'
twins engine recipe (Verdandi): what is in this folder and under which licence.
 twins-engine.exe, twins-build.ps1   Verdandi (GPL-3.0)
 zstd.exe, libzstd.dll               zstd (BSD-3-Clause, or GPL-2.0 at your choice), from the MSYS2 package named in twins-packages.lock; it only unpacks the compiler files
 sc-headers                          the SuperCollider plug-in interface headers (GPL-3.0), tag and commit in the SuperCollider source pin of Verdandi
 The compiler (MSYS2 UCRT64 gcc) is NOT in this folder: it is downloaded on your PC when the engine of the script twins has to be built, checked by checksum, used once and deleted.
 The engine of twins is NOT in this folder either. It is built from the files of your own copy of the script twins, on your PC, and stays there.
TXT
du -sk "$OUT"
