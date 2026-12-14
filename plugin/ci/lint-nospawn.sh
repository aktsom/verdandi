#!/usr/bin/env bash
# The plug-in must never start another program (the owner's rule for stage P0). This fails when the plug-in sources contain a call that could.
set -eu
cd "$(dirname "${BASH_SOURCE[0]}")/../src"
if grep -nE '\b(CreateProcess[AW]?|ShellExecute[AW]?|WinExec|system|popen|_popen|execv|execl|execvp|execlp|execve|fork|posix_spawn|LoadLibrary[AW]?)\s*\(' ./*.cpp ./*.h; then
    echo "FAIL: the plug-in sources start a program or load a library"
    exit 1
fi
echo "ok: no call in plugin/src starts a program"
