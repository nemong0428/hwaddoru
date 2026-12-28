@echo off
setlocal DisableDelayedExpansion
set "target=both"
if "%~1"=="" goto ready
if /i "%~1"=="both" goto ready
if /i "%~1"=="supermassive" set "target=supermassive"
if /i "%~1"=="ott" set "target=ott"
if "%target%"=="both" exit /b 1
:ready
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -STA -File "%~dp0PrivatePlugins.ps1" -Plugin %target%
set "result=%errorlevel%"
if "%result%"=="0" exit /b 0
if "%result%"=="2" exit /b 2
echo.
echo Setup did not finish. Leave Windows security policy unchanged.
echo You can install the official x64 VST3 from the vendor and select its folder.
if /i not "%target%"=="ott" echo https://valhalladsp.com/shop/reverb/valhalla-supermassive/
echo If you have the official x64 VST3, review the vendor terms first.
echo Copy only your licensed file to PrivatePlugins beside Hwaddoru.exe.
if /i not "%target%"=="ott" echo ValhallaSupermassive.vst3 6.0.1     https://valhalladsp.com/policies/
if /i not "%target%"=="supermassive" echo OTT.vst3 1.37                      https://xferrecords.com/freeware
echo Do not share your PrivatePlugins folder.
echo You can also select the official VST3 folder in Hwaddoru setup.
pause
exit /b 1
