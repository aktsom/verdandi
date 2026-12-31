@echo off
setlocal EnableExtensions
rem Verdandi MIDI Probe: uninstaller. Removes exactly the three folders listed in
rem   %ProgramData%\Verdandi MIDI Probe\installed.txt
rem (written by install.cmd), then that list itself. Nothing else: the log file and the Verdandi Companion plug-ins are never touched.
set "REC=%ProgramData%\Verdandi MIDI Probe"
if exist "%REC%\installed.txt" goto :have
echo Nothing to remove: there is no list of installed files ^(%REC%\installed.txt^).
if not "%PROBE_NO_PAUSE%"=="1" pause
exit /b 0

:have
net session >nul 2>&1
if not errorlevel 1 goto :run
findstr /i /c:"%CommonProgramFiles%" "%REC%\installed.txt" >nul 2>&1
if errorlevel 1 goto :run
echo The plug-ins were installed in the shared VST3 folder, which is protected by Windows.
echo The uninstaller needs ADMINISTRATOR rights to remove them; Windows will ask you to allow it.
if not "%PROBE_NO_PAUSE%"=="1" pause
powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process -FilePath '%~f0' -Verb RunAs -Wait"
exit /b 0

:run
set "FAILED=0"
for /f "usebackq tokens=* delims=" %%L in ("%REC%\installed.txt") do call :one "%%L"
if "%FAILED%"=="1" goto :partial
del /q "%REC%\installed.txt"
rmdir "%REC%" 2>nul
echo Uninstalled.
goto :end
:partial
echo Some folders could not be removed ^(is Ableton still running?^). Close it and run uninstall.cmd again.
:end
if not "%PROBE_NO_PAUSE%"=="1" pause
exit /b %FAILED%

:one
set "P=%~1"
if /i "%P:~0,4%"=="DIR|" goto :dir
for %%N in ("%P%") do set "NAME=%%~nxN"
if /i "%NAME%"=="Verdandi MIDI Probe A 16 buses.vst3" goto :ours
if /i "%NAME%"=="Verdandi MIDI Probe B 1 main plus 15 off.vst3" goto :ours
if /i "%NAME%"=="Verdandi MIDI Probe C 15 aux.vst3" goto :ours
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
:dir
set "D=%P:~4%"
rmdir "%D%" 2>nul
exit /b 0
