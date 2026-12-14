#!/usr/bin/env bash
# Stage P1: the plug-in starts exactly one program, norns-companion, and only from src/launch.cpp (the one allowed place). Any such call anywhere else fails.
set -eu
cd "$(dirname "${BASH_SOURCE[0]}")/../src"
if grep -nE '\b(CreateProcess[AW]?|ShellExecute[AW]?|WinExec|system|popen|_popen|execv|execl|execvp|execlp|execve|fork|posix_spawn|LoadLibrary[AW]?)\s*\(' $(ls ./*.cpp ./*.h | grep -v '^./launch.cpp$'); then
    echo "FAIL: the plug-in sources start a program or load a library"
    exit 1
fi
echo "ok: only src/launch.cpp can start a program"
