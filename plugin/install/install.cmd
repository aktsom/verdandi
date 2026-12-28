@echo off
setlocal EnableExtensions
rem Verdandi Companion Test: installer.
rem   install.cmd                 install for all users into  C:\Program Files\Common Files\VST3   (needs administrator rights)
rem   install.cmd "D:\My VST3"    install into a folder of your own (no administrator rights needed); tell Ableton to use that folder
rem The installer only copies the three folders  "Verdandi Companion Test ...vst3"  and writes a list of what it copied to
rem   %ProgramData%\Verdandi Companion Test\installed.txt   (uninstall.cmd removes exactly that list and nothing else).
set "HERE=%~dp0"
set "SRC1=%HERE%Verdandi Companion Test 6 mono.vst3"
set "SRC2=%HERE%Verdandi Companion Test 3 stereo.vst3"
set "SRC3=%HERE%Verdandi Companion Test SINGLE.vst3"
set "REC=%ProgramData%\Verdandi Companion Test"
set "DEST=%~1"
set "SYSTEM=0"
if "%DEST%"=="" (
  set "DEST=%CommonProgramFiles%\VST3"
  set "SYSTEM=1"
)
if not exist "%SRC1%\Contents" ( echo ERROR: the folder "%SRC1%" is missing. Unzip the whole zip file first, then run install.cmd. & goto :fail )
if not exist "%SRC2%\Contents" ( echo ERROR: the folder "%SRC2%" is missing. Unzip the whole zip file first, then run install.cmd. & goto :fail )
if not exist "%SRC3%\Contents" ( echo ERROR: the folder "%SRC3%" is missing. Unzip the whole zip file first, then run install.cmd. & goto :fail )

if "%SYSTEM%"=="1" (
  net session >nul 2>&1
  if errorlevel 1 (
    echo.
    echo This installs into the shared VST3 folder
    echo     %DEST%
    echo That folder is protected by Windows, so the installer needs ADMINISTRATOR rights.
    echo Windows will now ask you to allow it ^(a "User Account Control" question^). Nothing else is changed on your PC.
    echo If you do not want that, close this window and run   install.cmd "C:\some\folder"   instead ^(see README.txt^).
    echo.
    if not "%COMPANION_NO_PAUSE%"=="1" pause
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
rem start a fresh list when none exists
if not exist "%REC%\installed.txt" type nul > "%REC%\installed.txt"

call :copyone "%SRC1%" "Verdandi Companion Test 6 mono.vst3" || goto :fail
call :copyone "%SRC2%" "Verdandi Companion Test 3 stereo.vst3" || goto :fail
call :copyone "%SRC3%" "Verdandi Companion Test SINGLE.vst3" || goto :fail
rem stage P1: the runtime (norns, SuperCollider ...) goes into a folder of its own below ProgramData, never into the folder of the standalone Verdandi; runtime.txt tells the plug-in where it is
if exist "%HERE%runtime\norns-companion.exe" (
  echo Installing the Verdandi runtime into: %REC%\runtime  ^(this takes a minute^)
  if exist "%REC%\runtime" rmdir /s /q "%REC%\runtime"
  xcopy "%HERE%runtime" "%REC%\runtime\" /e /i /y /q >nul
  if errorlevel 1 goto :fail
  >"%REC%\runtime.txt" echo %REC%\runtime
  >>"%REC%\installed.txt" echo RUNTIME^|%REC%\runtime
) else (
  echo NOTE: this zip has no runtime folder: the plug-ins will start but say that Verdandi is not installed.
)
if "%MADE_DIR%"=="1" >>"%REC%\installed.txt" echo DIR^|%DEST%

echo.
echo Done. Installed:
echo     %DEST%\Verdandi Companion Test 6 mono.vst3
echo     %DEST%\Verdandi Companion Test 3 stereo.vst3
echo     %DEST%\Verdandi Companion Test SINGLE.vst3
if exist "%REC%\runtime.txt" echo     %REC%\runtime  ^(the Verdandi runtime^)
echo List of what was installed: %REC%\installed.txt
if "%SYSTEM%"=="1" echo Next: start Ableton Live and rescan plug-ins ^(Preferences - Plug-ins - Rescan^), or just restart Live.
if "%SYSTEM%"=="0" echo Next: in Ableton Live open Preferences - Plug-ins, switch on "Use VST3 Plug-In Custom Folder" and choose that folder, then Rescan.
if not "%COMPANION_NO_PAUSE%"=="1" pause
exit /b 0

:copyone
rem %1 source folder, %2 name of the folder inside DEST
set "T=%DEST%\%~2"
if exist "%T%" rmdir /s /q "%T%"
xcopy "%~1" "%T%\" /e /i /y /q >nul
if errorlevel 1 exit /b 1
>>"%REC%\installed.txt" echo %T%
exit /b 0

:fail
echo.
echo Installation FAILED. Nothing else was changed. See README.txt, or send the text above.
if not "%COMPANION_NO_PAUSE%"=="1" pause
exit /b 1
