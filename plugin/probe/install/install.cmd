@echo off
setlocal EnableExtensions
rem Verdandi Probe Params: installer (a TEST plug-in; it is not Verdandi).
rem   install.cmd                 install for all users into  C:\Program Files\Common Files\VST3   (needs administrator rights)
rem   install.cmd "D:\My VST3"    install into a folder of your own (no administrator rights needed); tell Ableton to use that folder
rem It copies only the two folders  "Verdandi Probe Params.vst3"  and  "Verdandi Probe Params Units.vst3"  and writes a list of what it copied to
rem   %ProgramData%\Verdandi Probe Params\installed.txt   (uninstall.cmd removes exactly that list and nothing else).
rem The Verdandi Companion plug-ins and their files are never touched.
set "HERE=%~dp0"
set "SRC1=%HERE%Verdandi Probe Params.vst3"
set "SRC2=%HERE%Verdandi Probe Params Units.vst3"
set "REC=%ProgramData%\Verdandi Probe Params"
set "DEST=%~1"
set "SYSTEM=0"
if "%DEST%"=="" (
  set "DEST=%CommonProgramFiles%\VST3"
  set "SYSTEM=1"
)
if not exist "%SRC1%\Contents" ( echo ERROR: the folder "%SRC1%" is missing. Unzip the whole zip file first, then run install.cmd. & goto :fail )
if not exist "%SRC2%\Contents" ( echo ERROR: the folder "%SRC2%" is missing. Unzip the whole zip file first, then run install.cmd. & goto :fail )

if "%SYSTEM%"=="1" (
  net session >nul 2>&1
  if errorlevel 1 (
    echo.
    echo This installs into the shared VST3 folder
    echo     %DEST%
    echo That folder is protected by Windows, so the installer needs ADMINISTRATOR rights.
    echo Windows will now ask you to allow it. Nothing else is changed on your PC.
    echo If you do not want that, close this window and run   install.cmd "C:\some\folder"   instead.
    echo.
    if not "%PROBE_NO_PAUSE%"=="1" pause
    powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process -FilePath '%~f0' -Verb RunAs -Wait"
    if errorlevel 1 ( echo Could not start the administrator window. & goto :fail )
    exit /b 0
  )
)

echo Installing into: %DEST%
set "MADE_DIR=0"
if exist "%DEST%" goto :dirok
mkdir "%DEST%"
if errorlevel 1 goto :fail
set "MADE_DIR=1"
:dirok
if not exist "%REC%" mkdir "%REC%"
if not exist "%REC%\installed.txt" type nul > "%REC%\installed.txt"
call :copyone "%SRC1%" "Verdandi Probe Params.vst3" || goto :fail
call :copyone "%SRC2%" "Verdandi Probe Params Units.vst3" || goto :fail
if "%MADE_DIR%"=="1" >>"%REC%\installed.txt" echo DIR^|%DEST%

echo.
echo Done. Installed:
echo     %DEST%\Verdandi Probe Params.vst3
echo     %DEST%\Verdandi Probe Params Units.vst3
echo List of what was installed: %REC%\installed.txt
if "%SYSTEM%"=="1" echo Next: close Ableton Live, start it again, and rescan plug-ins ^(Preferences - Plug-ins - Rescan^).
if "%SYSTEM%"=="0" echo Next: in Ableton Live open Preferences - Plug-ins, switch on "Use VST3 Plug-In Custom Folder", choose that folder, then Rescan.
if not "%PROBE_NO_PAUSE%"=="1" pause
exit /b 0

:copyone
set "T=%DEST%\%~2"
if exist "%T%" rmdir /s /q "%T%"
xcopy "%~1" "%T%\" /e /i /y /q >nul
if errorlevel 1 exit /b 1
>>"%REC%\installed.txt" echo %T%
exit /b 0

:fail
echo.
echo Installation FAILED. Nothing else was changed. Send the text above.
if not "%PROBE_NO_PAUSE%"=="1" pause
exit /b 1
