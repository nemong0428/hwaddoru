@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "ERRORLEVEL="
set "RANDOM="
set "results=%~dp0test-results"
if not exist "%results%\" (
    mkdir "%results%" || goto write_failed
)
set "trial=%results%\run-%RANDOM%-%RANDOM%"
mkdir "%trial%" || goto write_failed
if /i "%~1"=="--require-samples" (
    type nul > "%trial%\require-samples" || goto write_failed
    if not exist "%trial%\require-samples" goto write_failed
)
if exist "%results%\verification.txt" (
    move /y "%results%\verification.txt" "%results%\verification.previous.txt" >nul || goto write_failed
)
if exist "%results%\plugins.txt" (
    move /y "%results%\plugins.txt" "%results%\plugins.previous.txt" >nul || goto write_failed
)

echo Running model, audio and sample checks. Please close the DAW first.
set "report=%trial%\verification.txt"
start "" /wait "%~dp0Hwaddoru.exe" --self-test "%trial%"
set "HWADDORU_TEST_EXIT=%ERRORLEVEL%"
if not exist "%report%" goto no_report
for %%F in ("%report%") do if "%%~zF"=="0" goto no_report
copy /b /y "%report%" "%results%\verification.txt" >nul || goto write_failed
type "%results%\verification.txt"
echo.
echo Results: "%results%\verification.txt"
if not "%HWADDORU_TEST_EXIT%"=="0" goto done

echo Running a separate check of the bundled Vial instrument.
set "report=%trial%\plugins\summary.txt"
start "" /wait "%~dp0Hwaddoru.exe" --check-plugins "%trial%\plugins"
set "HWADDORU_TEST_EXIT=%ERRORLEVEL%"
if not exist "%report%" goto no_report
for %%F in ("%report%") do if "%%~zF"=="0" goto no_report
copy /b /y "%report%" "%results%\plugins.txt" >nul || goto write_failed
type "%results%\plugins.txt"
echo.
echo Results: "%results%\plugins.txt"
goto done

:no_report
echo Missing or empty report: "%report%"
echo Close Hwaddoru, check the extracted files and try again.
if "%HWADDORU_TEST_EXIT%"=="0" set "HWADDORU_TEST_EXIT=1"

:done
echo Exit code: %HWADDORU_TEST_EXIT%
pause
exit /b %HWADDORU_TEST_EXIT%

:write_failed
echo Cannot write the test results. Extract the full ZIP to a writable folder and try again.
pause
exit /b 1
