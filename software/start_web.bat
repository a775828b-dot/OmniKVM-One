@echo off
cd /d "%~dp0"
echo Starting OmniKVM-One Rev 4.0 Low-Latency Web Console on http://127.0.0.1:8765 ...
"%~dp0..\.venv\Scripts\python.exe" "%~dp0web_app.py" --host 127.0.0.1 --http-port 8765
pause
