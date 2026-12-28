@echo off
setlocal DisableDelayedExpansion
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -File "%~dp0FAMISYNTH-II.ps1"
set "result=%errorlevel%"
if "%result%"=="2" exit /b 2
if not "%result%"=="0" (
    echo FAMISYNTH-II setup stopped. Leave Windows security settings unchanged.
    echo Manual setup: review the official terms and get the Windows x64 VST3 ZIP.
    echo Copy "into VST3 folder\FAMISYNTH-II" with its contents to "Instruments\FAMISYNTH-II" next to Hwaddoru.exe.
    echo Put the .vstpreset files in its Presets subfolder and reopen Hwaddoru.
    echo Official page: https://mu-station.chillout.jp/plugins/FAMISYNTH-II/index.html
)
pause
exit /b %result%
