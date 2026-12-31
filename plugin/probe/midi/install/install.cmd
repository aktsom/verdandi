@echo off
setlocal EnableExtensions
rem Verdandi MIDI Probe: installer (a TEST plug-in; it is not Verdandi).
rem   install.cmd                 install for all users into  C:\Program Files\Common Files\VST3   (needs administrator rights)
rem   install.cmd "D:\My VST3"    install into a folder of your own (no administrator rights needed); tell Ableton to use that folder
rem It copies only the three folders  "Verdandi MIDI Probe A 16 buses.vst3", "Verdandi MIDI Probe B 1 main plus 15 off.vst3", "Verdandi MIDI Probe C 15 aux.vst3"
rem and writes a list of what it copied to   %ProgramData%\Verdandi MIDI Probe\installed.txt   (uninstall.cmd removes exactly that list and nothing else).
rem The Verdandi Companion plug-ins, the parameter probe and their files are never touched.
set "HERE=%~dp0"
set "N1=Verdandi MIDI Probe A 16 buses.vst3"
set "N2=Verdandi MIDI Probe B 1 main plus 15 off.vst3"
set "N3=Verdandi MIDI Probe C 15 aux.vst3"
set "REC=%ProgramData%\Verdandi MIDI Probe"
set "DEST=%~1"
set "SYSTEM=0"
if "%DEST%"=="" (
  set "DEST=%CommonProgramFiles%\VST3"
  set "SYSTEM=1"
)
if not exist "%HERE%%N1%\Contents" ( echo ERROR: the folder "%HERE%%N1%" is missing. Unzip the whole zip file first, then run install.cmd. & goto :fail )
if not exist "%HERE%%N2%\Contents" ( echo ERROR: the folder "%HERE%%N2%" is missing. Unzip the whole zip file first, then run install.cmd. & goto :fail )
if not exist "%HERE%%N3%\Contents" ( echo ERROR: the folder "%HERE%%N3%" is missing. Unzip the whole zip file first, then run install.cmd. & goto :fail )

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
call :copyone "%HERE%%N1%" "%N1%" || goto :fail
call :copyone "%HERE%%N2%" "%N2%" || goto :fail
call :copyone "%HERE%%N3%" "%N3%" || goto :fail
if "%MADE_DIR%"=="1" >>"%REC%\installed.txt" echo DIR^|%DEST%

echo.
echo Done. Installed:
echo     %DEST%\%N1%
echo     %DEST%\%N2%
echo     %DEST%\%N3%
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
