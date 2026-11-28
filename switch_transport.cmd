@echo off
setlocal
cd /d "%~dp0"
set "TRACKER_PY=%IDF_PYTHON_ENV_PATH%\Scripts\python.exe"
if exist "%TRACKER_PY%" goto run
set "TRACKER_PY=C:\Espressif\tools\python\v6.1\venv\Scripts\python.exe"
if exist "%TRACKER_PY%" goto run
set "TRACKER_PY=python.exe"
:run
"%TRACKER_PY%" tools\switch_transport.py
set "TRACKER_EXIT=%errorlevel%"
if "%TRACKER_EXIT%"=="0" (
    timeout /t 3 /nobreak >nul 2>nul
) else (
    pause
)
exit /b %TRACKER_EXIT%
