@echo off
setlocal EnableExtensions EnableDelayedExpansion
rem Verdandi Companion Test: uninstaller. Removes exactly the folders listed in
rem   %ProgramData%\Verdandi Companion Test\installed.txt
rem (written by install.cmd), then that list itself. Nothing else: your log file and other plug-ins are never touched.
set "REC=%ProgramData%\Verdandi Companion Test"
if exist "%REC%\installed.txt" goto :have
echo Nothing to remove: there is no list of installed files ^(%REC%\installed.txt^).
if not "%COMPANION_NO_PAUSE%"=="1" pause
exit /b 0

:have
rem plug-ins in the protected shared folder need administrator rights to remove
net session >nul 2>&1
if not errorlevel 1 goto :run
findstr /i /c:"%CommonProgramFiles%" "%REC%\installed.txt" >nul 2>&1
if errorlevel 1 goto :run
echo The plug-ins were installed in the shared VST3 folder, which is protected by Windows.
echo The uninstaller needs ADMINISTRATOR rights to remove them; Windows will ask you to allow it.
if not "%COMPANION_NO_PAUSE%"=="1" pause
powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process -FilePath '%~f0' -Verb RunAs -Wait"
exit /b 0

:run
set "FAILED=0"
for /f "usebackq tokens=* delims=" %%L in ("%REC%\installed.txt") do call :one "%%L"
if "%FAILED%"=="1" goto :partial
del /q "%REC%\installed.txt"
if exist "%REC%\runtime.txt" del /q "%REC%\runtime.txt"
rmdir "%REC%" 2>nul
echo Uninstalled.
goto :end
:partial
echo Some folders could not be removed ^(is Ableton still running?^). Close it and run uninstall.cmd again.
:end
if not "%COMPANION_NO_PAUSE%"=="1" pause
exit /b %FAILED%

:one
set "P=%~1"
if /i "%P:~0,4%"=="DIR|" goto :dir
if /i "%P:~0,8%"=="RUNTIME|" goto :runtime
for %%N in ("%P%") do set "NAME=%%~nxN"
rem only ever a folder that we named ourselves
if /i "%NAME%"=="Verdandi Companion Test 6 mono.vst3" goto :ours
if /i "%NAME%"=="Verdandi Companion Test 3 stereo.vst3" goto :ours
if /i "%NAME%"=="Verdandi Companion Test SINGLE.vst3" goto :ours
echo skipped ^(not one of ours^): %P%
exit /b 0
:ours
if not exist "%P%" echo already gone: %P%
if not exist "%P%" exit /b 0
rmdir /s /q "%P%"
if exist "%P%" set "FAILED=1"
if exist "%P%" echo COULD NOT remove %P%
if not exist "%P%" echo removed %P%
exit /b 0
:runtime
rem the runtime folder that install.cmd copied: only the folder named runtime inside our own ProgramData folder
set "R=%P:~8%"
if /i not "%R%"=="%REC%\runtime" echo skipped ^(not ours^): %R%
if /i not "%R%"=="%REC%\runtime" exit /b 0
if not exist "%R%" exit /b 0
rmdir /s /q "%R%"
if exist "%R%" set "FAILED=1"
if exist "%R%" echo COULD NOT remove %R%
if not exist "%R%" echo removed %R%
exit /b 0
:dir
rem a folder that install.cmd created itself, removed only when it is empty
set "D=%P:~4%"
rmdir "%D%" 2>nul
exit /b 0
