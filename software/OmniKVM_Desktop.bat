@echo off
setlocal
cd /d "%~dp0"

:: Start backend silently if port 8765 is not listening yet
powershell -NoProfile -Command "try { (Invoke-WebRequest -UseBasicParsing -Uri 'http://127.0.0.1:8765/api/status' -TimeoutSec 1) | Out-Null; exit 0 } catch { exit 1 }"
if errorlevel 1 (
    start "" /B "%~dp0..\.venv\Scripts\pythonw.exe" "%~dp0web_app.py" --host 127.0.0.1 --http-port 8765
    timeout /t 2 /nobreak >nul
)

:: Launch standalone borderless desktop app window (no address bar, no tabs) via Edge or Chrome
set "APP_URL=http://127.0.0.1:8765"
if exist "%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe" (
    start "" "%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe" --app=%APP_URL% --window-size=1440,900
    exit /b 0
)
if exist "%ProgramFiles%\Microsoft\Edge\Application\msedge.exe" (
    start "" "%ProgramFiles%\Microsoft\Edge\Application\msedge.exe" --app=%APP_URL% --window-size=1440,900
    exit /b 0
)
if exist "%ProgramFiles%\Google\Chrome\Application\chrome.exe" (
    start "" "%ProgramFiles%\Google\Chrome\Application\chrome.exe" --app=%APP_URL% --window-size=1440,900
    exit /b 0
)
start "" "%APP_URL%"
